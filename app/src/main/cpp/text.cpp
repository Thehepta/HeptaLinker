#include <jni.h>
#include <string>

// 原生实现，不再是固定命名
static jstring stringFromJNI(JNIEnv *env, jobject thiz) {
    std::string hello = "Hello from C++";
    return env->NewStringUTF(hello.c_str());
}

// 方法表：Java方法名、签名、原生函数指针
static const JNINativeMethod gMethods[] = {
        {
                "stringFromJNI",                // Java 方法名
                "()Ljava/lang/String;",         // 方法签名
                (void *) stringFromJNI
        }
};

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* /*reserved*/) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        return JNI_ERR;
    }

    // 这里填完整类名：包名换成 / 分隔
    const char* className = "com/example/heptalinker/MainActivity";
    jclass clazz = env->FindClass(className);
    if (clazz == nullptr) {
        return JNI_ERR;
    }

    int methodCount = sizeof(gMethods) / sizeof(gMethods[0]);
    if (env->RegisterNatives(clazz, gMethods, methodCount) < 0) {
        return JNI_ERR;
    }

    return JNI_VERSION_1_6;
}