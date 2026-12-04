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
#include <utility>
#include <vector>
#include "linker_debug.h"
#include <sys/syscall.h>
#include <sys/utsname.h>
#include "ziparchive/zip_archive.h"
#include "linker_utils.h"
#include "linker_translate_path.h"
#include "linker_bridge.h"




void set_native_library(std::vector<std::string> strdir){
    NativeLibraryDir = std::move(strdir);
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
            soinfo* find_si = static_cast<soinfo *>(find_library(name));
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
    const char *new_name = name;
    if (translateSystemPathToApexPath(name, &name_to_apex)) {
        new_name = name_to_apex.c_str();
        if (!file_exists(new_name)) {
            DEBUG("dlopen %s does not exist, not translating",
                   new_name);
        } else {
            DEBUG("dlopen translation accepted: using %s", new_name);
        }
    }
    return find_library(new_name);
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
