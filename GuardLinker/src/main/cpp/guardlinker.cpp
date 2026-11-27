#include <jni.h>
#include <string>

#include "entry.h"


extern "C"
JNIEXPORT void JNICALL
Java_com_hepta_guardlinker_linker_nativeLoad(JNIEnv *env, jclass clazz, jstring filename,
                                             jobject loader) {
    const char *libname = env->GetStringUTFChars(filename, nullptr);
    custom_dlopen(libname);
}