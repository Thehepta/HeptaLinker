//
// Created by chic on 2023/11/26.
//

#include <cstdio>
#include <locale>
#include <linux/ashmem.h>
#include "linker.h"
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <vector>
#include "elf_symbol_resolver.h"
#include "linker_debug.h"
#include <sys/syscall.h>
#include <sys/utsname.h>
#include "ziparchive/zip_archive.h"
#include "linker_utils.h"
#include "linker_translate_path.h"


std::vector<soinfo*> g_hepta_soinfo_list;
std::vector<soinfo*> g_system_soinfo_list;

void add_system_soinfo(soinfo* si){
    g_hepta_soinfo_list.push_back(si);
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

soinfo* (*solist_get_head)();
soinfo* (*solist_get_somain)();
char* (*soinfo_get_soname)(soinfo*);
std::unordered_map<uintptr_t, soinfo*> *g_soinfo_handles_map;
soinfo* solist;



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
        LOGE("get_soname : %s",ret_name);
        LOGE("get_soname == null so->realpath: %s",((soinfo*)sonext)->get_realpath());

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

soinfo* find_library(const char *soname) {

    soinfo *hlsi = find_hepta_loadlibrary(soname);
    if(hlsi == nullptr){
        hlsi = find_system_library_byname(soname);
        if(hlsi != nullptr){
            soinfo *custom_si  = new soinfo();
            custom_si->set_soname(soname);
            custom_si->transform(hlsi);
            add_system_soinfo(custom_si);
            return custom_si;
        }

    }
    return hlsi;
}

const char* fix_dt_needed(const char* dt_needed, const char* sopath __unused) {
#if !defined(__LP64__)
    int app_target_api_level = android_get_application_target_sdk_version();
    if (app_target_api_level < 23) {
        const char* bname = basename(dt_needed);
        if (bname != dt_needed) {
            DL_WARN_documented_change(23,
                                      "invalid-dt_needed-entries-enforced-for-api-level-23",
                                      "library \"%s\" has invalid DT_NEEDED entry \"%s\"",
                                      sopath, dt_needed, app_target_api_level);
//      add_dlwarning(sopath, "invalid DT_NEEDED entry",  dt_needed);
        }

        return bname;
    }
#endif
    return dt_needed;
}


void LoadTask::soload( ) {

    SymbolLookupList lookup_list;

    for (const ElfW(Dyn)* d = get_elf_reader().dynamic(); d->d_tag != DT_NULL; ++d) {
        if (d->d_tag == DT_NEEDED) {
            const char* name = fix_dt_needed(get_elf_reader().get_string(d->d_un.d_val), get_elf_reader().name());
            LOGE("NEED name: %s",name);
            soinfo* find_si = find_library(name);
            SymbolLookupLib SyLib = find_si->get_lookup_lib(true);
            lookup_list.addSymbolLib(SyLib);
        }
    }


    address_space_params  default_params;
    load(&default_params);
    get_soinfo()->prelink_image();
    get_soinfo()->set_dt_flags_1(get_soinfo()->get_dt_flags_1() | DF_1_GLOBAL);
    lookup_list.addSymbolLib(get_soinfo()->get_lookup_lib(false));
    get_soinfo()->link_image(lookup_list);
    get_soinfo()->set_linked();
    get_soinfo()->call_constructors();
}



void LoadTask::hack() {
    ElfReader & elfReader = get_elf_reader();
    elfReader.loaded_phdr();
}


static bool realpath_fd(int fd, std::string* realpath) {
    // proc_self_fd needs to be large enough to hold "/proc/self/fd/" plus an
    // integer, plus the NULL terminator.
    char proc_self_fd[32];
    // We want to statically allocate this large buffer so that we don't grow
    // the stack by too much.
    static char buf[PATH_MAX];

    sprintf(proc_self_fd, "/proc/self/fd/%d", fd);
    auto length = readlink(proc_self_fd, buf, sizeof(buf));
    if (length == -1) {

        return false;
    }

    realpath->assign(buf, length);
    return true;
}


static int open_library_in_zipfile(const char* const input_path,
                                   off64_t* file_offset, std::string* realpath) {
    std::string normalized_path;
    if (!normalize_path(input_path, &normalized_path)) {
        return -1;
    }

    const char* const path = normalized_path.c_str();
    TRACE("Trying zip file open from path \"%s\" -> normalized \"%s\"", input_path, path);

    // Treat an '!/' separator inside a path as the separator between the name
    // of the zip file on disk and the subdirectory to search within it.
    // For example, if path is "foo.zip!/bar/bas/x.so", then we search for
    // "bar/bas/x.so" within "foo.zip".
    const char* const separator = strstr(path, kZipFileSeparator);
    if (separator == nullptr) {
        return -1;
    }

    char buf[512];
    if (strlcpy(buf, path, sizeof(buf)) >= sizeof(buf)) {
        PRINT("Warning: ignoring very long library path: %s", path);
        return -1;
    }

    buf[separator - path] = '\0';

    const char* zip_path = buf;
    const char* file_path = &buf[separator - path + 2];

    ZipArchiveHandle handle;

    int fd = TEMP_FAILURE_RETRY(open(zip_path, O_RDONLY | O_CLOEXEC));
    if (fd == -1) {
        return false;
    }

    if (OpenArchiveFd(fd, "", &handle) != 0) {
        // invalid zip-file (?)
        CloseArchive(handle);
        return false;
    }



    ZipEntry entry;

    if (FindEntry(handle, file_path, &entry) != 0) {
        // Entry was not found.
        close(fd);
        return -1;
    }

    // Check if it is properly stored
    if (entry.method != kCompressStored || (entry.offset % PAGE_SIZE) != 0) {
        close(fd);
        return -1;
    }

    *file_offset = entry.offset;

    if (realpath_fd(fd, realpath)) {
        *realpath += separator;
    } else {
        if (!is_first_stage_init()) {
            PRINT("warning: unable to get realpath for the library \"%s\". Will use given path.",
                  normalized_path.c_str());
        }
        *realpath = normalized_path;
    }

    return fd;
}

void *custom_dlopen(int fd){
    ElfReader readers_map;
    struct stat st;
    if(fstat(fd,&st) == -1){
        perror("custom_dlopen: open failed ");
        close(fd);
        return nullptr;
    }

    LoadTask* task =  new LoadTask("file_data", nullptr, nullptr, readers_map);
    task->set_fd(fd, false);
    task->set_file_offset(0);
    task->set_file_size(st.st_size);
    soinfo* si = new soinfo(nullptr, ""/*real path*/, nullptr, 0, RTLD_GLOBAL);
    task->set_soinfo(si);

    if (!task->read()) {
        task->set_soinfo(nullptr);
        return nullptr;
    }
    const ElfReader& elf_reader = task->get_elf_reader();
    for (const ElfW(Dyn)* d = elf_reader.dynamic(); d->d_tag != DT_NULL; ++d) {
        if (d->d_tag == DT_RUNPATH) {
            si->set_dt_runpath(elf_reader.get_string(d->d_un.d_val));
        }
        if (d->d_tag == DT_SONAME) {
            si->set_soname(elf_reader.get_string(d->d_un.d_val));
        }
    }


    task->soload();
    task->hack();
    soinfo *ret_si = task->get_soinfo();
    delete task;
    return ret_si;
}


// Checks if the file exists and not a directory.
static bool file_exists(const char* path) {
    struct stat s;

    if (stat(path, &s) != 0) {
        return false;
    }

    return S_ISREG(s.st_mode);
}


void *do_dlopen(const char *name) {

    std::string name_to_apex;
    if (translateSystemPathToApexPath(name, &name_to_apex)) {
        const char* new_name = name_to_apex.c_str();
        if (!file_exists(new_name)) {
            DEBUG("dlopen %s does not exist, not translating",
                   new_name);
        } else {
            DEBUG("dlopen translation accepted: using %s", new_name);
            name = new_name;
        }
    }
    const char* translated_name = name;

    soinfo *si = find_library(name);

    const android_dlextinfo* extinfo;
    std::string realpath;
    off64_t file_offset = 0;
    int fd = -1;
    if (strstr(name, kZipFileSeparator) != nullptr) {
        fd = open_library_in_zipfile(name, &file_offset, &realpath);
    }
    if (fd == -1) {
        fd = open(name, O_RDWR);
        if (!realpath_fd(fd, &realpath)) {
            if (!is_first_stage_init()) {
                PRINT("warning: unable to get realpath for the library \"%s\". Will use given path.", name);
            }
            realpath = name;
        }
    }
    return custom_dlopen(fd);
}

void *custom_dlopen(const char *name){

    return do_dlopen(name);
}



void *custom_dlsym(void *si,const char* syn_name) {
    SymbolName symbol_name(syn_name);
    const ElfW(Sym)* sym = ((soinfo*)si)->find_symbol_by_name(symbol_name, nullptr);
    if(sym== nullptr){
        return nullptr;
    }
    void *sym_func_addr = reinterpret_cast<void *>(sym->st_value + ((soinfo*)si)->load_bias);
    return sym_func_addr;
}
