
#include <dlfcn.h>
#include <linux/elf.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <fstream>
#include "vector"
#include <elf.h>
#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <string>
#include <vector>
#include <algorithm>
#include "linker_soinfo.h"
#include <memory>
#define LINE_MAX 2048

#ifdef __LP64__
#define __PRI_64_prefix "l"
#define __PRI_PTR_prefix "l"
#else
#define __PRI_64_prefix "ll"
#define __PRI_PTR_prefix
#endif

#define PRIxPTR __PRI_PTR_prefix "x" /* uintptr_t */


typedef struct elfctx {
    void *header;

    uintptr_t load_bias;

    ElfW(Shdr) * sym_sh_;
    ElfW(Shdr) * dynsym_sh_;

    const char *strtab_;
    ElfW(Sym) * symtab_;

    const char *dynstrtab_;
    ElfW(Sym) * dynsymtab_;

    size_t nbucket_;
    size_t nchain_;
    uint32_t *bucket_;
    uint32_t *chain_;

    size_t gnu_nbucket_;
    uint32_t *gnu_bucket_;
    uint32_t *gnu_chain_;
    uint32_t gnu_maskwords_;
    uint32_t gnu_shift2_;
    ElfW(Addr) * gnu_bloom_filter_;
} elf_ctx_t;



typedef struct _RuntimeModule {
    char path[1024];
    void *load_address;
} RuntimeModule;

typedef uintptr_t addr_t;

static std::vector<RuntimeModule> *modules;

static std::vector<RuntimeModule> & getProcessMapWithProcMaps(){
    if (modules == nullptr) {
        modules = new std::vector<RuntimeModule>();
    }

    FILE *fp = fopen("/proc/self/maps", "r");
    if (fp == nullptr)
        return *modules;

    while (!feof(fp)) {
        char line_buffer[LINE_MAX + 1];
        fgets(line_buffer, LINE_MAX, fp);

        // ignore the rest of characters
        if (strlen(line_buffer) == LINE_MAX && line_buffer[LINE_MAX] != '\n') {
            // Entry not describing executable data. Skip to end of line to set up
            // reading the next entry.
            int c;
            do {
                c = getc(fp);
            } while ((c != EOF) && (c != '\n'));
            if (c == EOF)
                break;
        }

        addr_t region_start, region_end;
        addr_t region_offset;
        char permissions[5] = {'\0'}; // Ensure NUL-terminated string.
        uint8_t dev_major = 0;
        uint8_t dev_minor = 0;
        long inode = 0;
        int path_index = 0;

        if (sscanf(line_buffer,
                   "%" PRIxPTR "-%" PRIxPTR " %4c "
                   "%" PRIxPTR " %hhx:%hhx %ld %n",
                   &region_start, &region_end, permissions, &region_offset, &dev_major, &dev_minor, &inode,
                   &path_index) < 7) {
            printf("/proc/self/maps parse failed!");
            fclose(fp);
            return *modules;
        }

        // check header section permission
        if (strcmp(permissions, "r--p") != 0 && strcmp(permissions, "r-xp") != 0)
            continue;

        // check elf magic number
        ElfW(Ehdr) *header = (ElfW(Ehdr) *)region_start;
        if (memcmp(header->e_ident, ELFMAG, SELFMAG) != 0) {
            continue;
        }

        char *path_buffer = line_buffer + path_index;
        if (*path_buffer == 0 || *path_buffer == '\n' || *path_buffer == '[')
            continue;
        RuntimeModule module;

        // strip
        if (path_buffer[strlen(path_buffer) - 1] == '\n') {
            path_buffer[strlen(path_buffer) - 1] = 0;
        }
        strncpy(module.path, path_buffer, sizeof(module.path) - 1);
        module.load_address = (void *)region_start;
        modules->push_back(module);

        printf("module: %s", module.path);
    }

    fclose(fp);
    return *modules;
}

bool ends_with(std::string_view str, std::string_view suffix) {
    return str.size() >= suffix.size() &&
           str.substr(str.size() - suffix.size()) == suffix;
}

RuntimeModule GetProcessMaps(const char *name) {
    auto modules = getProcessMapWithProcMaps();
    for (auto module : modules) {
        if (ends_with(module.path, name) != 0) {
            return module;
        }
    }

    return RuntimeModule{0};
}


int ElfCtxInit(elf_ctx_t *ctx, void *header_) {
    ElfW(Ehdr) *ehdr = (ElfW(Ehdr) *)header_;
    ctx->header = ehdr;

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
                if (ctx->load_bias == 0)
                    ctx->load_bias = ehdr_addr - (phdr[i].p_vaddr - phdr[i].p_offset);
            } else if (phdr[i].p_type == PT_PHDR) {
                ctx->load_bias = (ElfW(Addr))phdr - phdr[i].p_vaddr;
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
        shstrtab = (char *)((addr_t)ehdr_addr + shstr_sh->sh_offset);

        for (size_t i = 0; i < ehdr->e_shnum; i++) {
            if (shdr[i].sh_type == SHT_SYMTAB) {
                sym_sh = &shdr[i];
                ctx->sym_sh_ = sym_sh;
                ctx->symtab_ = (ElfW(Sym) *)(ehdr_addr + shdr[i].sh_offset);
            } else if (shdr[i].sh_type == SHT_STRTAB && strcmp(shstrtab + shdr[i].sh_name, ".strtab") == 0) {
                str_sh = &shdr[i];
                ctx->strtab_ = (const char *)(ehdr_addr + shdr[i].sh_offset);
            } else if (shdr[i].sh_type == SHT_DYNSYM) {
                dynsym_sh = &shdr[i];
                ctx->dynsym_sh_ = dynsym_sh;
                ctx->dynsymtab_ = (ElfW(Sym) *)(ehdr_addr + shdr[i].sh_offset);
            } else if (shdr[i].sh_type == SHT_STRTAB && strcmp(shstrtab + shdr[i].sh_name, ".dynstr") == 0) {
                dynstr_sh = &shdr[i];
                ctx->dynstrtab_ = (const char *)(ehdr_addr + shdr[i].sh_offset);
            }
        }
    }

    return 0;
}

static void *iterateSymbolTableImpl(const char *symbol_name, ElfW(Sym) * symtab, const char *strtab, int count) {
    for (int i = 0; i < count; ++i) {
        ElfW(Sym) *sym = symtab + i;
        const char *symbol_name_ = strtab + sym->st_name;
        if (strcmp(symbol_name_, symbol_name) == 0) {
            return (void *)sym->st_value;
        }
    }
    return NULL;
}

void *linkerElfCtxIterateSymbolTable(elf_ctx_t *ctx, const char *symbol_name) {
    void *result = NULL;
    if (ctx->symtab_ && ctx->strtab_) {
        size_t count = ctx->sym_sh_->sh_size / sizeof(ElfW(Sym));
        result = iterateSymbolTableImpl(symbol_name, ctx->symtab_, ctx->strtab_, count);
        if (result)
            return result;
    }

    if (ctx->dynsymtab_ && ctx->dynstrtab_) {
        size_t count = ctx->dynsym_sh_->sh_size / sizeof(ElfW(Sym));
        result = iterateSymbolTableImpl(symbol_name, ctx->dynsymtab_, ctx->dynstrtab_, count);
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


struct FindCtx {
    uintptr_t   target;    /* 输入：要查的地址 */
    const char* dlpi_name;
    bool  found;
};


class ELFInfo {
public:
    ELFInfo()  { printf("ctor\n"); }
    ~ELFInfo() { printf("dtor\n"); }   // 离开作用域自动执行
    void run(){};
};

static int callback(struct dl_phdr_info *info, size_t size, void *data){
    static bool first = false;
    FindCtx * findCtx = (FindCtx * )data;

    if(findCtx->target == info->dlpi_addr){
        findCtx->dlpi_name = info->dlpi_name;
        findCtx->found = true;
        return 1;
    }
    return 0;//返回0 --> 继续遍历
}

bool get_android_linker_info(FindCtx &findCtx) {
    findCtx.found = false;
    findCtx.target = get_linker_base();
    dl_iterate_phdr(callback, &findCtx);//遍历so
//    auto s = std::make_unique<ELFInfo>();   // C++14
//    s->run();
    return findCtx.found;
}

static int callback2(struct dl_phdr_info *info, size_t size, void *data){
    static bool first = false;
    FindCtx * findCtx = (FindCtx * )data;
    if(strstr(info->dlpi_name,findCtx->dlpi_name)){
        findCtx->dlpi_name = info->dlpi_name;
        findCtx->target = info->dlpi_addr;
        findCtx->found = true;
        return 1;
    }
    return 0;//返回0 --> 继续遍历
}

bool get_android_lib_info(FindCtx &findCtx) {
    findCtx.found = false;
    findCtx.target = get_linker_base();
    dl_iterate_phdr(callback2, &findCtx);//遍历so
//    auto s = std::make_unique<ELFInfo>();   // C++14
//    s->run();
    return findCtx.found;
}



uintptr_t elfFile_Symbol_resolver_off(const char *lib_path, const char *fun_name){

    uintptr_t result = -1;

    elf_ctx_t ctx;
    memset(&ctx, 0, sizeof(elf_ctx_t));
    size_t file_size = 0;
    {
        struct stat s;
        int rt = stat(lib_path, &s);
        if (rt != 0) {
//            printf("mmap %s failed\n", lib_path);
            return -1;
        }
        file_size = s.st_size;
    }
    int fd = open(lib_path, O_RDONLY, 0);
    if (fd < 0) {
//        printf("%s open failed\n", lib_path);
        return -1;
    }

    // auto align
    uint8_t* mmap_buffer = (uint8_t *)mmap(0, file_size, PROT_READ | PROT_WRITE, MAP_FILE | MAP_PRIVATE, fd, 0);
    if (mmap_buffer == MAP_FAILED) {
//        printf("mmap %s failed\n", lib_path);
        return -1;
    }

    ElfCtxInit(&ctx, mmap_buffer);
    result = (uintptr_t)(linkerElfCtxIterateSymbolTable(&ctx, fun_name));
    close(fd);
    munmap(mmap_buffer,file_size);
    return result;
}

uintptr_t elfFile_Symbol_resolver_addr(const char *library_name, const char *symbol_name) {
    uintptr_t result = 0;
    FindCtx  findCtx{};
    elf_ctx_t ctx;
    memset(&ctx, 0, sizeof(elf_ctx_t));
    findCtx.dlpi_name = library_name;
    if(get_android_lib_info(findCtx)){
        uintptr_t off = elfFile_Symbol_resolver_off(findCtx.dlpi_name,symbol_name);
        return (uintptr_t)findCtx.target + off;
    }
    return result;
}
















