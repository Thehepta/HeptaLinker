//
// Created by chic on 2023/6/2.
//

#pragma once
#include "link.h"

struct FindCtx {
    uintptr_t   target_base_addr;    /* 输入：要查的地址 */
    const char* dlpi_name;
    bool  found = false;
};

class ELFInfo {
public:
    ELFInfo(){};
    bool init(const char * lib_path, uintptr_t lib_mem_load_addr);
    uintptr_t iterate_symbol_table(const char *symbol_name, ElfW(Sym) * symtab, const char *strtab, int count);
    uintptr_t get_symbol_addr(const char *symbol_name);
    uintptr_t get_symbol_off(const char *symbol_name);

    ~ELFInfo();

private:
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

    void * mmap_buffer;
    size_t file_size = 0;
    uintptr_t lib_mem_load_addr;
};
bool get_android_linker_info(FindCtx &findCtx);
bool get_android_lib_info(FindCtx &findCtx);
uintptr_t elfFile_Symbol_resolver_addr(const char *library_name, const char *symbol_name) ;
