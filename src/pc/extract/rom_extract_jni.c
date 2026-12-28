/* JNI wrapper for com.vdavid003.sm64port.NativeExtractor (see
 * java-prototype NativeExtractor.java for the contract). Compiles to an
 * empty TU off Android so the standalone harness can include it in builds. */
#if defined(__ANDROID__) || defined(RE_JNI_FORCE)
#include <jni.h>
#include <stdlib.h>
#include <string.h>

#include "rom_extract.h"

typedef struct {
    JNIEnv *env;
    jobject callback;   /* global ref, or NULL */
    jmethodID on_progress;
} jni_progress_t;

static void jni_progress(void *user, int percent, const char *stage) {
    jni_progress_t *p = (jni_progress_t *)user;
    if (!p->callback || !p->on_progress) return;
    jstring jstage = (*p->env)->NewStringUTF(p->env, stage ? stage : "");
    if (!jstage) return;
    (*p->env)->CallVoidMethod(p->env, p->callback, p->on_progress,
                              (jint)percent, jstage);
    (*p->env)->DeleteLocalRef(p->env, jstage);
    if ((*p->env)->ExceptionCheck(p->env))
        (*p->env)->ExceptionClear(p->env); /* progress must not fail extraction */
}

JNIEXPORT jint JNICALL
Java_com_vdavid003_sm64port_NativeExtractor_extract(
    JNIEnv *env, jclass clazz, jstring rom_path, jstring out_dir,
    jstring region, jobject callback) {
    (void)clazz;
    if (!rom_path || !out_dir || !region) return RE_ERR_IO;
    const char *rom = (*env)->GetStringUTFChars(env, rom_path, NULL);
    const char *out = (*env)->GetStringUTFChars(env, out_dir, NULL);
    const char *reg = (*env)->GetStringUTFChars(env, region, NULL);
    if (!rom || !out || !reg) {
        if (rom) (*env)->ReleaseStringUTFChars(env, rom_path, rom);
        if (out) (*env)->ReleaseStringUTFChars(env, out_dir, out);
        if (reg) (*env)->ReleaseStringUTFChars(env, region, reg);
        return RE_ERR_IO;
    }
    jni_progress_t prog = { env, NULL, NULL };
    if (callback) {
        jclass cb_class = (*env)->GetObjectClass(env, callback);
        if (cb_class) {
            prog.on_progress = (*env)->GetMethodID(
                env, cb_class, "onProgress", "(ILjava/lang/String;)V");
            (*env)->DeleteLocalRef(env, cb_class);
        }
        if (prog.on_progress)
            prog.callback = (*env)->NewGlobalRef(env, callback);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    int rc = rom_extract(rom, out, reg,
                         prog.callback ? jni_progress : NULL, &prog);
    if (prog.callback) (*env)->DeleteGlobalRef(env, prog.callback);
    (*env)->ReleaseStringUTFChars(env, rom_path, rom);
    (*env)->ReleaseStringUTFChars(env, out_dir, out);
    (*env)->ReleaseStringUTFChars(env, region, reg);
    return (jint)rc;
}
#endif /* __ANDROID__ || RE_JNI_FORCE */
