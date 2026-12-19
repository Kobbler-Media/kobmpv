#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <android/native_window_jni.h>
#include <libavcodec/jni.h>
#include <mpv/client.h>

#include "kobmpv_bd.h"
#include "subtitle_window.h"

typedef struct {
    mpv_handle *mpv;
    jobject surface;
    struct subtitle_window *subtitles;
} Player;

static jclass event_class, string_class, long_class, double_class, boolean_class;
static jmethodID event_init, string_from_bytes, long_of, double_of, boolean_of;
static jstring utf8_name;
static int app_context_set;

static jclass global_class(JNIEnv *env, const char *name) {
    jclass local = (*env)->FindClass(env, name);
    jclass global = (*env)->NewGlobalRef(env, local);
    (*env)->DeleteLocalRef(env, local);
    return global;
}

JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    JNIEnv *env;
    if ((*vm)->GetEnv(vm, (void **) &env, JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    // MediaCodec and the AudioTrack output reach Java through the VM FFmpeg holds.
    av_jni_set_java_vm(vm, NULL);
    event_class = global_class(env, "dev/kobbler/mpv/MpvEvent");
    event_init = (*env)->GetMethodID(env, event_class, "<init>", "(IIJLjava/lang/String;Ljava/lang/Object;I)V");
    string_class = global_class(env, "java/lang/String");
    string_from_bytes = (*env)->GetMethodID(env, string_class, "<init>", "([BLjava/lang/String;)V");
    long_class = global_class(env, "java/lang/Long");
    long_of = (*env)->GetStaticMethodID(env, long_class, "valueOf", "(J)Ljava/lang/Long;");
    double_class = global_class(env, "java/lang/Double");
    double_of = (*env)->GetStaticMethodID(env, double_class, "valueOf", "(D)Ljava/lang/Double;");
    boolean_class = global_class(env, "java/lang/Boolean");
    boolean_of = (*env)->GetStaticMethodID(env, boolean_class, "valueOf", "(Z)Ljava/lang/Boolean;");
    jstring name = (*env)->NewStringUTF(env, "UTF-8");
    utf8_name = (*env)->NewGlobalRef(env, name);
    (*env)->DeleteLocalRef(env, name);
    return JNI_VERSION_1_6;
}

// Not NewStringUTF: that takes modified UTF-8, and a title or path from a file can hold
// characters outside the BMP, which CheckJNI aborts the process over.
static jstring to_jstring(JNIEnv *env, const char *s) {
    if (!s) return NULL;
    jsize len = (jsize) strlen(s);
    jbyteArray bytes = (*env)->NewByteArray(env, len);
    (*env)->SetByteArrayRegion(env, bytes, 0, len, (const jbyte *) s);
    jstring out = (*env)->NewObject(env, string_class, string_from_bytes, bytes, utf8_name);
    (*env)->DeleteLocalRef(env, bytes);
    return out;
}

static Player *player(jlong handle) { return (Player *) (intptr_t) handle; }

JNIEXPORT jlong JNICALL Java_dev_kobbler_mpv_Mpv_nativeCreate(JNIEnv *env, jclass cls, jobject context) {
    if (!app_context_set) {
        av_jni_set_android_app_ctx((*env)->NewGlobalRef(env, context), NULL);
        app_context_set = 1;
    }
    mpv_handle *mpv = mpv_create();
    if (!mpv) return 0;
    Player *p = calloc(1, sizeof(Player));
    p->mpv = mpv;
    p->subtitles = subtitle_window_New();
    return (jlong) (intptr_t) p;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeInitialize(JNIEnv *env, jclass cls, jlong h) {
    return mpv_initialize(player(h)->mpv);
}

JNIEXPORT void JNICALL Java_dev_kobbler_mpv_Mpv_nativeDestroy(JNIEnv *env, jclass cls, jlong h) {
    Player *p = player(h);
    mpv_terminate_destroy(p->mpv);
    if (p->surface) (*env)->DeleteGlobalRef(env, p->surface);
    subtitle_window_Free(p->subtitles);
    free(p);
}

JNIEXPORT void JNICALL Java_dev_kobbler_mpv_Mpv_nativeWakeup(JNIEnv *env, jclass cls, jlong h) {
    mpv_wakeup(player(h)->mpv);
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetOption(JNIEnv *env, jclass cls, jlong h, jstring name, jstring value) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    const char *v = (*env)->GetStringUTFChars(env, value, NULL);
    int result = mpv_set_option_string(player(h)->mpv, n, v);
    (*env)->ReleaseStringUTFChars(env, name, n);
    (*env)->ReleaseStringUTFChars(env, value, v);
    return result;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeCommand(JNIEnv *env, jclass cls, jlong h, jobjectArray args, jlong reply) {
    jsize count = (*env)->GetArrayLength(env, args);
    const char **argv = calloc(count + 1, sizeof(char *));
    jstring *strings = calloc(count, sizeof(jstring));
    for (jsize i = 0; i < count; i++) {
        strings[i] = (*env)->GetObjectArrayElement(env, args, i);
        argv[i] = (*env)->GetStringUTFChars(env, strings[i], NULL);
    }
    int result = reply ? mpv_command_async(player(h)->mpv, (uint64_t) reply, argv) : mpv_command(player(h)->mpv, argv);
    for (jsize i = 0; i < count; i++) {
        (*env)->ReleaseStringUTFChars(env, strings[i], argv[i]);
        (*env)->DeleteLocalRef(env, strings[i]);
    }
    free(strings);
    free(argv);
    return result;
}

JNIEXPORT jstring JNICALL Java_dev_kobbler_mpv_Mpv_nativeGetString(JNIEnv *env, jclass cls, jlong h, jstring name) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    char *value = mpv_get_property_string(player(h)->mpv, n);
    (*env)->ReleaseStringUTFChars(env, name, n);
    jstring out = to_jstring(env, value);
    mpv_free(value);
    return out;
}

JNIEXPORT jobject JNICALL Java_dev_kobbler_mpv_Mpv_nativeGet(JNIEnv *env, jclass cls, jlong h, jstring name, jint format) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    union { int64_t i; double d; int f; } v;
    int result = mpv_get_property(player(h)->mpv, n, (mpv_format) format, &v);
    (*env)->ReleaseStringUTFChars(env, name, n);
    if (result < 0) return NULL;
    switch (format) {
    case MPV_FORMAT_INT64: return (*env)->CallStaticObjectMethod(env, long_class, long_of, (jlong) v.i);
    case MPV_FORMAT_DOUBLE: return (*env)->CallStaticObjectMethod(env, double_class, double_of, v.d);
    case MPV_FORMAT_FLAG: return (*env)->CallStaticObjectMethod(env, boolean_class, boolean_of, (jboolean) (v.f != 0));
    default: return NULL;
    }
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetString(JNIEnv *env, jclass cls, jlong h, jstring name, jstring value) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    const char *v = (*env)->GetStringUTFChars(env, value, NULL);
    int result = mpv_set_property_string(player(h)->mpv, n, v);
    (*env)->ReleaseStringUTFChars(env, name, n);
    (*env)->ReleaseStringUTFChars(env, value, v);
    return result;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetLong(JNIEnv *env, jclass cls, jlong h, jstring name, jlong value) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    int64_t v = value;
    int result = mpv_set_property(player(h)->mpv, n, MPV_FORMAT_INT64, &v);
    (*env)->ReleaseStringUTFChars(env, name, n);
    return result;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetDouble(JNIEnv *env, jclass cls, jlong h, jstring name, jdouble value) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    double v = value;
    int result = mpv_set_property(player(h)->mpv, n, MPV_FORMAT_DOUBLE, &v);
    (*env)->ReleaseStringUTFChars(env, name, n);
    return result;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetFlag(JNIEnv *env, jclass cls, jlong h, jstring name, jboolean value) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    int v = value ? 1 : 0;
    int result = mpv_set_property(player(h)->mpv, n, MPV_FORMAT_FLAG, &v);
    (*env)->ReleaseStringUTFChars(env, name, n);
    return result;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeObserve(JNIEnv *env, jclass cls, jlong h, jstring name, jint format, jlong id) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    int result = mpv_observe_property(player(h)->mpv, (uint64_t) id, n, (mpv_format) format);
    (*env)->ReleaseStringUTFChars(env, name, n);
    return result;
}

JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeRequestLog(JNIEnv *env, jclass cls, jlong h, jstring level) {
    const char *l = (*env)->GetStringUTFChars(env, level, NULL);
    int result = mpv_request_log_messages(player(h)->mpv, l);
    (*env)->ReleaseStringUTFChars(env, level, l);
    return result;
}

// mpv's Android outputs take the Surface itself as the window id, so it must outlive the
// window: the previous one's reference goes only once mpv has been told to drop it.
JNIEXPORT jint JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetSurface(JNIEnv *env, jclass cls, jlong h, jobject surface) {
    Player *p = player(h);
    jobject next = surface ? (*env)->NewGlobalRef(env, surface) : NULL;
    int64_t wid = (int64_t) (intptr_t) next;
    subtitle_window_SetVideo(p->subtitles, wid);
    int result = mpv_set_option(p->mpv, "wid", MPV_FORMAT_INT64, &wid);
    if (p->surface) (*env)->DeleteGlobalRef(env, p->surface);
    p->surface = next;
    return result;
}

JNIEXPORT void JNICALL Java_dev_kobbler_mpv_Mpv_nativeSetSubtitleSurface(JNIEnv *env, jclass cls, jlong h, jobject surface, jint width, jint height) {
    Player *p = player(h);
    ANativeWindow *window = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    subtitle_window_Set(p->subtitles, window, width, height);
    if (!window) return;
    ANativeWindow_release(window);
    // Paused, mpv draws nothing until something it would draw changes: an empty overlay counts.
    mpv_command_async(p->mpv, 0, (const char *[]) {"osd-overlay", "1", "ass-events", "", NULL});
}

static jobject property_value(JNIEnv *env, mpv_event_property *prop) {
    if (!prop->data) return NULL;
    switch (prop->format) {
    case MPV_FORMAT_INT64: return (*env)->CallStaticObjectMethod(env, long_class, long_of, (jlong) *(int64_t *) prop->data);
    case MPV_FORMAT_DOUBLE: return (*env)->CallStaticObjectMethod(env, double_class, double_of, *(double *) prop->data);
    case MPV_FORMAT_FLAG: return (*env)->CallStaticObjectMethod(env, boolean_class, boolean_of, (jboolean) (*(int *) prop->data != 0));
    case MPV_FORMAT_STRING: return to_jstring(env, *(char **) prop->data);
    default: return NULL;
    }
}

JNIEXPORT jobject JNICALL Java_dev_kobbler_mpv_Mpv_nativeWaitEvent(JNIEnv *env, jclass cls, jlong h, jdouble timeout) {
    mpv_event *event = mpv_wait_event(player(h)->mpv, timeout);
    if (event->event_id == MPV_EVENT_NONE) return NULL;
    jstring name = NULL;
    jobject value = NULL;
    jint reason = 0;
    switch (event->event_id) {
    case MPV_EVENT_PROPERTY_CHANGE: {
        mpv_event_property *prop = event->data;
        name = to_jstring(env, prop->name);
        value = property_value(env, prop);
        break;
    }
    case MPV_EVENT_END_FILE: {
        mpv_event_end_file *end = event->data;
        reason = end->reason;
        if (end->reason == MPV_END_FILE_REASON_ERROR) value = to_jstring(env, mpv_error_string(end->error));
        break;
    }
    case MPV_EVENT_LOG_MESSAGE: {
        mpv_event_log_message *log = event->data;
        name = to_jstring(env, log->prefix);
        value = to_jstring(env, log->text);
        reason = log->log_level;
        break;
    }
    default:
        break;
    }
    return (*env)->NewObject(env, event_class, event_init, (jint) event->event_id, (jint) event->error,
                             (jlong) event->reply_userdata, name, value, reason);
}

JNIEXPORT void JNICALL Java_dev_kobbler_mpv_Mpv_installDiscIo(JNIEnv *env, jclass cls, jstring ca_file) {
    const char *path = ca_file ? (*env)->GetStringUTFChars(env, ca_file, NULL) : NULL;
    kobmpv_bd_install(path);
    if (path) (*env)->ReleaseStringUTFChars(env, ca_file, path);
}
