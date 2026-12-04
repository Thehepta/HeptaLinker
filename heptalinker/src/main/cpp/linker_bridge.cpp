//
// Created by chic on 2026/12/3.
//

#include <sys/cdefs.h>
#include "linker_bridge.h"
#include <cstdint>
#include <fcntl.h>
#include "elf_symbol_resolver.h"
#include "vector"
#include "linker_soinfo.h"
#include "linker_utils.h"
#include "linker_debug.h"
#include "linker.h"

soinfo* (*solist_get_head)();
soinfo* (*solist_get_somain)();
char* (*soinfo_get_soname)(soinfo*);

std::unordered_map<uintptr_t, soinfo*> *g_soinfo_handles_map;
soinfo* solist;

std::vector<soinfo*> g_hepta_soinfo_list;
std::vector<soinfo*> g_system_soinfo_list;

std::vector<std::string> NativeLibraryDir;

void add_system_soinfo(soinfo* si){
    g_system_soinfo_list.push_back(si);
}

void add_hepta_soinfo(soinfo* si){
    g_hepta_soinfo_list.push_back(si);
}


bool remove_hepta_soinfo(soinfo* si){
    auto it = std::find(g_hepta_soinfo_list.begin(), g_hepta_soinfo_list.end(), si);
    if (it != g_hepta_soinfo_list.end()) {
        g_hepta_soinfo_list.erase(it); // 删除第一个匹配的元素
        return true;
    }
    return false;
}


soinfo*  find_hepta_loadlibrary(const char * libname){

    int length = strlen(libname);
    for (soinfo* si : g_hepta_soinfo_list) {
        if(strncmp(libname,si->get_soname(), length)==0){
            return si;
        }
    }
    for (soinfo* si : g_system_soinfo_list) {
        if(strncmp(libname,si->get_soname(), length)==0){
            return si;
        }
    }
    return nullptr;
}

__unused __attribute__((constructor(101)))
void system_Linker_init(){

    uintptr_t result = 0;
    FindCtx  findCtx{};
    if(get_android_linker_info(findCtx)){
        ELFInfo elfinfo;
        if(elfinfo.init(findCtx.dlpi_name,findCtx.target_base_addr)){
            solist = reinterpret_cast<soinfo *>(elfinfo.get_symbol_addr("__dl__ZL6solist"));
            solist_get_head = reinterpret_cast<soinfo *(*)()>(elfinfo.get_symbol_addr("__dl__Z15solist_get_headv"));
            solist_get_somain = reinterpret_cast<soinfo *(*)()>(elfinfo.get_symbol_addr("__dl__Z17solist_get_somainv"));
            soinfo_get_soname = reinterpret_cast<char *(*)(soinfo *)>(elfinfo.get_symbol_addr("__dl__ZNK6soinfo10get_sonameEv"));
            g_soinfo_handles_map =  reinterpret_cast<std::unordered_map<uintptr_t, soinfo *> *>(elfinfo.get_symbol_addr("__dl_g_soinfo_handles_map"));
        }
    }
}

static soinfo* soinfo_from_handle(void* handle) {
    if ((reinterpret_cast<uintptr_t>(handle) & 1) != 0) {
        auto it = g_soinfo_handles_map->find(reinterpret_cast<uintptr_t>(handle));
        if (it == g_soinfo_handles_map->end()) {
            return nullptr;
        } else {
            return it->second;
        }
    }

    return static_cast<soinfo*>(handle);
}

static inline uintptr_t untag_address(uintptr_t p) {
#if defined(__aarch64__)
    return p & ((1ULL << 56) - 1);
#else
    return p;
#endif
}

template <typename T>
static inline T* untag_address(T* p) {
    return reinterpret_cast<T*>(untag_address(reinterpret_cast<uintptr_t>(p)));
}

//通过动态计算结构内部成员的位置，循环找到soinfo 内部的next的位置，然后通过next进行遍历
soinfo* find_all_library_byname(const char* soname){
    std::vector<void *> linker_solist;

    static uintptr_t *solist_head = NULL;
    if (!solist_head)
        solist_head = (uintptr_t *)solist_get_head();


    static uintptr_t somain = 0;

    if (!somain)
        somain = (uintptr_t)solist_get_somain();

    // Generate the name for an offset.
#define PARAM_OFFSET(type_, member_) __##type_##__##member_##__offset_
#define STRUCT_OFFSET PARAM_OFFSET
    int STRUCT_OFFSET(solist, next) = 0;
    for (size_t i = 0; i < 1024 / sizeof(void *); i++) {
        if (*(uintptr_t *)((uintptr_t)solist_head + i * sizeof(void *)) == somain) {
            STRUCT_OFFSET(solist, next) = i * sizeof(void *);
            break;
        }
    }

    linker_solist.push_back(solist_head);

    uintptr_t sonext = 0;
    sonext = *(uintptr_t *)((uintptr_t)solist_head + STRUCT_OFFSET(solist, next));
    while (sonext) {
        linker_solist.push_back((void *)sonext);
        sonext = *(uintptr_t *)((uintptr_t)sonext + STRUCT_OFFSET(solist, next));
        if(sonext == 0){
            continue;
        }
        char* ret_name = soinfo_get_soname(reinterpret_cast<soinfo *>(sonext));
//        LOGE("get_soname : %s",ret_name);
//        LOGE("get_soname == null so->realpath: %s",((soinfo*)sonext)->get_realpath());

    }

    return nullptr;
}

std::vector<soinfo *> find_all_library_name2() {
    std::vector<soinfo *> linker_solist;
    //过滤掉第一个
    for (soinfo *si = solist->next; si != nullptr; si = si->next) {
        char *ret_name = soinfo_get_soname(reinterpret_cast<soinfo *>(si));
        linker_solist.push_back(si);
    }
    return linker_solist;
}

soinfo* find_system_library_byname(const char* soname) {

//    dlopen(soname,)

    for (soinfo* si = solist_get_head(); si != nullptr; si = si->next) {
        char* ret_name = soinfo_get_soname(si);
        if(ret_name!= nullptr){
            if(0 == strncmp(ret_name,soname, strlen(soname))) {
                return si;
            }
        }
    }
    return nullptr;
}

soinfo* find_containing_library(const void* p) {

    ElfW(Addr) address = reinterpret_cast<ElfW(Addr)>(untag_address(p));
    for (soinfo* si = solist_get_head(); si != nullptr; si = si->next) {
        if (address < si->base || address - si->base >= si->size) {
            continue;
        }
        ElfW(Addr) vaddr = address - si->load_bias;
        for (size_t i = 0; i != si->phnum; ++i) {
            const ElfW(Phdr)* phdr = &si->phdr[i];
            if (phdr->p_type != PT_LOAD) {
                continue;
            }
            if (vaddr >= phdr->p_vaddr && vaddr < phdr->p_vaddr + phdr->p_memsz) {
                return si;
            }
        }
    }
    return nullptr;
}

soinfo* find_loaded_library_by_soname(const char *soname) {

    if (strchr(soname, '/') != nullptr) {
        return nullptr;
    }

    soinfo *hlsi = find_hepta_loadlibrary(soname);
    if(hlsi == nullptr){
        hlsi = find_system_library_byname(soname);
        if(hlsi != nullptr){
            auto *custom_si  = new soinfo();
            custom_si->set_soname(soname);
            custom_si->transform(hlsi);
            add_system_soinfo(custom_si);
            return custom_si;
        }

    }
    return hlsi;
}




// 传入的是一个os的绝对路径
int open_library_at_path(const char *path, off64_t *off64, std::string *realpath) {

    int fd = -1;
    if (strstr(path, kZipFileSeparator) != nullptr) {
        fd = open_library_in_zipfile(path, off64, realpath);
    }
    if (fd == -1) {
        fd = open(path, O_RDWR);
        if (!realpath_fd(fd, realpath)) {
            if (!is_first_stage_init()) {
                PRINT("warning: unable to get realpath for the library \"%s\". Will use given path.", path);
            }
            *realpath = path;
        }
    }
    return fd;
}

bool format_path(char* buf, size_t buf_size, const char* path, const char* name) {
    int n = snprintf(buf, buf_size, "%s/%s", path, name);
    if (n < 0 || n >= static_cast<int>(buf_size)) {
        PRINT("Warning: ignoring very long library path: %s/%s", path, name);
        return false;
    }

    return true;
}

// 传入的是一个os的名字，需要从系统库和预制路径中寻找so
int open_library_on_paths(const char *name, off64_t *off64, std::vector<std::string>& paths,
                          std::string *realpath) {
    for (const auto& path : paths) {
        char buf[512];
        if (!format_path(buf, sizeof(buf), path.c_str(), name)) {
            continue;
        }

        int fd = open_library_at_path( buf, off64, realpath);
        if (fd != -1) {
            return fd;
        }
    }
    return -1;
}

int open_library(const char *name, off64_t* file_offset, std::string *realpath){
    if (strchr(name, '/') != nullptr) {
        return open_library_at_path( name, file_offset, realpath);
    }
    return open_library_on_paths( name, file_offset, NativeLibraryDir, realpath);
}




bool load_library(const char *name,soinfo* si) {
    std::string realpath;
    off64_t file_offset;

    int fd = open_library(name, &file_offset, &realpath);
    if (fd == -1) {
        return false;
    }
    struct stat st;
    if(fstat(fd,&st) == -1){
        perror("custom_dlopen: open failed ");
        close(fd);
        return false;
    }
    ElfReader readers_map;
    LoadTask task (name, nullptr, nullptr, readers_map);
    task.set_fd(fd, false);
    task.set_file_offset(file_offset);
    task.set_file_size(st.st_size);
    task.set_soinfo(si);
    if (!task.read()) {
        return false;
    }
    const ElfReader& elf_reader = task.get_elf_reader();
    for (const ElfW(Dyn)* d = elf_reader.dynamic(); d->d_tag != DT_NULL; ++d) {
        if (d->d_tag == DT_RUNPATH) {
            si->set_dt_runpath(elf_reader.get_string(d->d_un.d_val));
        }
        if (d->d_tag == DT_SONAME) {
            si->set_soname(elf_reader.get_string(d->d_un.d_val));
        }
    }

    task.soload();
    task.hack();
    return true;
}

void* find_library(const char *soname) {

    void *hlsi = find_loaded_library_by_soname(soname);
    if(hlsi == nullptr){
        auto* si = new soinfo();
        if(load_library(soname,si)){
            hlsi = si;
            add_hepta_soinfo(si);
        } else{
            delete si;
        }
    }
    return hlsi;
}

