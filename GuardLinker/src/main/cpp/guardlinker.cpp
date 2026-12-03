#include <jni.h>
#include <string>
#include <vector>

#include "heptalinker.h"
#include "jni_proxy.h"
#include <android/log.h>

#define LOG_TAG "Guardlinker"
#define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

std::vector<std::string> getNativeLibraryDir(JNIEnv *env, jobject classLoader) {
    std::vector<std::string> result;
    if (classLoader == nullptr) {
        return result;
    }

    // 1. 找到 BaseDexClassLoader
    jclass baseDexCls = env->FindClass("dalvik/system/BaseDexClassLoader");
    if (baseDexCls == nullptr) {
        LOGE("BaseDexClassLoader not found");
        return result;
    }

    // 2. 判断 loader 是否是 BaseDexClassLoader 实例
    jboolean isInstance = env->IsInstanceOf(classLoader, baseDexCls);
    if (!isInstance) {
        env->DeleteLocalRef(baseDexCls);
        return result;
    }

    // 3. BaseDexClassLoader.pathList 字段
    jfieldID pathListFid = env->GetFieldID(baseDexCls, "pathList", "Ldalvik/system/DexPathList;");
    if (pathListFid == nullptr) {
        LOGE("pathList field id fail");
        env->DeleteLocalRef(baseDexCls);
        return result;
    }
    jobject pathListObj = env->GetObjectField(classLoader, pathListFid);
    if (pathListObj == nullptr) {
        env->DeleteLocalRef(baseDexCls);
        return result;
    }

    // 4. DexPathList.nativeLibraryDirectories
    jclass dexPathListCls = env->FindClass("dalvik/system/DexPathList");
    if (dexPathListCls == nullptr) {
        LOGE("DexPathList not found");
        env->DeleteLocalRef(baseDexCls);
        env->DeleteLocalRef(pathListObj);
        return result;
    }
    jfieldID nativeLibDirsFid = env->GetFieldID(dexPathListCls, "nativeLibraryDirectories", "Ljava/util/List;");
    if (nativeLibDirsFid == nullptr) {
        LOGE("nativeLibraryDirectories fid fail");
        env->DeleteLocalRef(baseDexCls);
        env->DeleteLocalRef(pathListObj);
        env->DeleteLocalRef(dexPathListCls);
        return result;
    }
    jobject listObj = env->GetObjectField(pathListObj, nativeLibDirsFid);
    if (listObj == nullptr) {
        env->DeleteLocalRef(baseDexCls);
        env->DeleteLocalRef(pathListObj);
        env->DeleteLocalRef(dexPathListCls);
        return result;
    }

    // 5. List 遍历：size() / get(index)
    jclass listCls = env->FindClass("java/util/List");
    jmethodID sizeMid = env->GetMethodID(listCls, "size", "()I");
    jmethodID getMid = env->GetMethodID(listCls, "get", "(I)Ljava/lang/Object;");
    jint size = env->CallIntMethod(listObj, sizeMid);

    // 6. File.getAbsolutePath()
    jclass fileCls = env->FindClass("java/io/File");
    jmethodID getAbsMid = env->GetMethodID(fileCls, "getAbsolutePath", "()Ljava/lang/String;");

    for (jint i = 0; i < size; i++) {
        jobject fileObj = env->CallObjectMethod(listObj, getMid, i);
        if (fileObj == nullptr) continue;
        jstring absPathJstr = (jstring) env->CallObjectMethod(fileObj, getAbsMid);
        if (absPathJstr != nullptr) {
            const char *cstr = env->GetStringUTFChars(absPathJstr, nullptr);
            if (cstr != nullptr) {
                result.emplace_back(cstr);
                env->ReleaseStringUTFChars(absPathJstr, cstr);
            }
            env->DeleteLocalRef(absPathJstr);
        }
        env->DeleteLocalRef(fileObj);
    }

    // 释放局部引用，防止溢出
    env->DeleteLocalRef(baseDexCls);
    env->DeleteLocalRef(pathListObj);
    env->DeleteLocalRef(dexPathListCls);
    env->DeleteLocalRef(listObj);
    env->DeleteLocalRef(listCls);
    env->DeleteLocalRef(fileCls);
    return result;
}

extern "C"
JNIEXPORT jstring JNICALL
Java_com_hepta_guardlinker_linker_nativeLoad(JNIEnv *env, jclass clazz, jstring filename,
                                             jobject loader) {
    const char *libname = env->GetStringUTFChars(filename, nullptr);
    std::vector<std::string> NativeLibraryDir = getNativeLibraryDir(env,loader);
    for (const auto& path :  NativeLibraryDir){
        LOGD("%s",path.c_str());
    }
    void* handle = custom_dlopen(libname);
    if(handle == nullptr){
        jclass cls = env->FindClass("java/lang/UnsatisfiedLinkError");
        if (cls == nullptr) return nullptr ;
        char msg[512];
        snprintf(msg, sizeof msg, "UnsatisfiedLinkError : %s: not resolvable",libname ? libname : "libunknown.so");
        env->ThrowNew(cls, msg);
        return nullptr;

    }
//    auto *JNI_OnLoadFn = reinterpret_cast<int (*)(JavaVM *, void *)>(custom_dlsym(handle, "JNI_OnLoad"));
//    if(JNI_OnLoadFn != nullptr){
//        JavaVM *vm;
//        env->GetJavaVM(reinterpret_cast<JavaVM **>(&vm));
//        void * linkerJniInvokeInterface = jni_hook_init(vm,loader);
//        JNI_OnLoadFn(static_cast<JavaVM *>(linkerJniInvokeInterface), nullptr);
//    }

    return nullptr;
}