#include <jni.h>
#include <string>
#include <android/dlext.h>

#include "heptalinker.h"
#include "jni_proxy.h"

extern "C"
JNIEXPORT void JNICALL
Java_com_hepta_guardlinker_linker_nativeLoad(JNIEnv *env, jclass clazz, jstring filename,
                                             jobject loader) {
    const char *libname = env->GetStringUTFChars(filename, nullptr);
    const android_dlextinfo* extinfo;
    void* handle = custom_dlopen(libname);
    if(handle == nullptr){
        jclass cls = env->FindClass("java/lang/UnsatisfiedLinkError");
        if (cls == nullptr) return;
        char msg[512];
        snprintf(msg, sizeof msg, "UnsatisfiedLinkError : %s: not resolvable",libname ? libname : "libunknown.so");
        env->ThrowNew(cls, msg);
        return;

    }
    auto *JNI_OnLoadFn = reinterpret_cast<int (*)(JavaVM *, void *)>(custom_dlsym(handle, "JNI_OnLoad"));
    if(JNI_OnLoadFn != nullptr){
        JavaVM *vm;
        env->GetJavaVM(reinterpret_cast<JavaVM **>(&vm));
        void * linkerJniInvokeInterface = jni_hook_init(vm,loader);
        JNI_OnLoadFn(static_cast<JavaVM *>(linkerJniInvokeInterface), nullptr);
    }
}