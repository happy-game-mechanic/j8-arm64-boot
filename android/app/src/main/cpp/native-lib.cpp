#include <jni.h>
extern "C" JNIEXPORT jstring JNICALL
Java_org_droiddiag_app_MainActivity_nativeVersion(JNIEnv *env, jobject) {
    return env->NewStringUTF("DroidDiag native bridge 0.1.0");
}
