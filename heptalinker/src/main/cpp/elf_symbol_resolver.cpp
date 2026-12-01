
#include <dlfcn.h>
#include <linux/elf.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <fstream>
#include <elf.h>
#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <string>
#include <vector>
#include <algorithm>
#include <memory>
#include "elf_symbol_resolver.h"


ELFInfo::~ELFInfo(){
    munmap(mmap_buffer,file_size);

}

bool ELFInfo::init(const char * lib_path, uintptr_t lib_mem_load_addr)  {
    this->lib_mem_load_addr = lib_mem_load_addr;
    {
        struct stat s;
        int rt = stat(lib_path, &s);
        if (rt != 0) {
            return false;
        }
        file_size = s.st_size;
    }
    int fd = open(lib_path, O_RDONLY, 0);
    if (fd < 0) {
        return false;
    }

    // auto align
    mmap_buffer = mmap(0, file_size, PROT_READ | PROT_WRITE, MAP_FILE | MAP_PRIVATE, fd, 0);
    if (mmap_buffer == MAP_FAILED) {
        return false;
    }
    close(fd);
    ElfW(Ehdr) *ehdr = (ElfW(Ehdr) *)mmap_buffer;
    this->header = ehdr;
    ElfW(Addr) ehdr_addr = (ElfW(Addr))ehdr;

    // Handle dynamic segment
    {
        ElfW(Addr) addr = 0;
        ElfW(Dyn) *dyn = NULL;
        ElfW(Phdr) *phdr = reinterpret_cast<ElfW(Phdr) *>(ehdr_addr + ehdr->e_phoff);
        for (size_t i = 0; i < ehdr->e_phnum; i++) {
            if (phdr[i].p_type == PT_DYNAMIC) {
                dyn = reinterpret_cast<ElfW(Dyn) *>(ehdr_addr + phdr[i].p_offset);
            } else if (phdr[i].p_type == PT_LOAD) {
                addr = ehdr_addr + phdr[i].p_offset - phdr[i].p_vaddr;
                if (this->load_bias == 0)
                    this->load_bias = ehdr_addr - (phdr[i].p_vaddr - phdr[i].p_offset);
            } else if (phdr[i].p_type == PT_PHDR) {
                this->load_bias = (ElfW(Addr))phdr - phdr[i].p_vaddr;
            }
        }
    }

    // Handle section
    {
        ElfW(Shdr) * dynsym_sh, *dynstr_sh;
        ElfW(Shdr) * sym_sh, *str_sh;

        ElfW(Shdr) *shdr = reinterpret_cast<ElfW(Shdr) *>(ehdr_addr + ehdr->e_shoff);

        ElfW(Shdr) *shstr_sh = NULL;
        shstr_sh = &shdr[ehdr->e_shstrndx];
        char *shstrtab = NULL;
        shstrtab = (char *)((uintptr_t)ehdr_addr + shstr_sh->sh_offset);

        for (size_t i = 0; i < ehdr->e_shnum; i++) {
            if (shdr[i].sh_type == SHT_SYMTAB) {
                sym_sh = &shdr[i];
                this->sym_sh_ = sym_sh;
                this->symtab_ = (ElfW(Sym) *)(ehdr_addr + shdr[i].sh_offset);
            } else if (shdr[i].sh_type == SHT_STRTAB && strcmp(shstrtab + shdr[i].sh_name, ".strtab") == 0) {
                str_sh = &shdr[i];
                this->strtab_ = (const char *)(ehdr_addr + shdr[i].sh_offset);
            } else if (shdr[i].sh_type == SHT_DYNSYM) {
                dynsym_sh = &shdr[i];
                this->dynsym_sh_ = dynsym_sh;
                this->dynsymtab_ = (ElfW(Sym) *)(ehdr_addr + shdr[i].sh_offset);
            } else if (shdr[i].sh_type == SHT_STRTAB && strcmp(shstrtab + shdr[i].sh_name, ".dynstr") == 0) {
                dynstr_sh = &shdr[i];
                this->dynstrtab_ = (const char *)(ehdr_addr + shdr[i].sh_offset);
            }
        }
    }
    return true;
}



uintptr_t ELFInfo::iterate_symbol_table(const char *symbol_name, ElfW(Sym) * symtab, const char *strtab, int count) {
    for (int i = 0; i < count; ++i) {
        ElfW(Sym) *sym = symtab + i;
        const char *symbol_name_ = strtab + sym->st_name;
        if (strcmp(symbol_name_, symbol_name) == 0) {
            return sym->st_value;
        }
    }
    return 0;
}
uintptr_t ELFInfo::get_symbol_addr(const char *symbol_name) {

    uintptr_t func_off = get_symbol_off(symbol_name);
    if(func_off != 0){
        return this->lib_mem_load_addr + func_off;
    }
    return 0;
}
uintptr_t ELFInfo::get_symbol_off(const char *symbol_name) {
    uintptr_t result = NULL;
    if (this->symtab_ && this->strtab_) {
        size_t count = this->sym_sh_->sh_size / sizeof(ElfW(Sym));
        result = iterate_symbol_table(symbol_name, this->symtab_, this->strtab_, count);
        if (result)
            return result;
    }

    if (this->dynsymtab_ && this->dynstrtab_) {
        size_t count = this->dynsym_sh_->sh_size / sizeof(ElfW(Sym));
        result = iterate_symbol_table(symbol_name, this->dynsymtab_, this->dynstrtab_, count);
        if (result)
            return result;
    }
    return NULL;
}







uintptr_t get_linker_base(){
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/auxv");

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        perror("fopen");
        return 0;
    }

    Elf64_auxv_t entry;  // 64位系统使用 Elf64_auxv_t
    unsigned long base_addr = 0;
    uintptr_t linker_addr = 0;
    unsigned long phdr = 0;
    int index = 0;


    while (fread(&entry, sizeof(entry), 1, fp) == 1) {
        unsigned long type = entry.a_type;
        unsigned long val = entry.a_un.a_val;
        //        printf("[%2d] %-20s = 0x%016lx", index, type_name, val);

        // 对特殊类型额外打印一些解释
        if (type == AT_BASE) {
            linker_addr = val;

        }
        // 如果已经读到 AT_NULL，后面就没有了
        if (type == AT_NULL) {
            break;
        }
        index++;
    }

    fclose(fp);
    return linker_addr;
}




bool get_android_linker_info(FindCtx &findCtx) {

    auto cb = [](struct dl_phdr_info *info, size_t /*size*/, void *data) -> int {
        auto* findCtx = static_cast<FindCtx*>(data);

        if(findCtx->target_base_addr == info->dlpi_addr){
            findCtx->dlpi_name = info->dlpi_name;
            findCtx->found = true;
            return 1;
        }
        return 0;//返回0 --> 继续遍历
    };

    findCtx.target_base_addr = get_linker_base();
    dl_iterate_phdr(cb, &findCtx);//遍历so
    return findCtx.found;
}

bool get_android_lib_info(FindCtx &findCtx)
{
    auto cb = [](struct dl_phdr_info *info, size_t /*size*/, void *data) -> int {
        FindCtx* ctx = static_cast<FindCtx*>(data);
        if (strstr(info->dlpi_name, ctx->dlpi_name)) {
            ctx->dlpi_name = info->dlpi_name;
            ctx->target_base_addr = info->dlpi_addr;
            ctx->found = true;
            return 1; // 1：停止遍历
        }
        return 0; // 0：继续下一个
    };

    dl_iterate_phdr(cb, &findCtx);
    return findCtx.found;
}

uintptr_t elfFile_Symbol_resolver_addr(const char *library_name, const char *symbol_name) {
    uintptr_t result = 0;
    FindCtx  findCtx{};
    findCtx.dlpi_name = library_name;
    if(get_android_lib_info(findCtx)){
        //    auto s = std::make_unique<ELFInfo>();   // C++14 自动析构
        ELFInfo elfinfo;
        if(elfinfo.init(findCtx.dlpi_name,findCtx.target_base_addr)){
            return elfinfo.get_symbol_addr(symbol_name);
        }
    }
    return result;
}
















