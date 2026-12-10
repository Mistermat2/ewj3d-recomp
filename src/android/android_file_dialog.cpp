#include <android/log.h>
#include <jni.h>

#include <vector>

#include "util/file.h"

// SAF picker results from EWJ3DActivity, delivered into recompui's async
// file-dialog bridge so the launcher's own ROM-select / mod-import flows work
// exactly like the desktop NFD path — no app restart involved.

namespace {
constexpr const char* kLogTag = "EWJ3DFileDialog";
}

extern "C" __attribute__((visibility("default"))) void Java_io_github_ewj3drecomp_EWJ3DActivity_nativeOnFileDialogResult(
    JNIEnv* env,
    jclass,
    jboolean success,
    jstring path) {
    const char* path_utf = (success && path != nullptr) ? env->GetStringUTFChars(path, nullptr) : nullptr;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "file dialog result: success=%d path=%s",
        success ? 1 : 0, path_utf != nullptr ? path_utf : "(none)");
    recompui::file::android_deliver_file_dialog_result(success, path_utf);
    if (path_utf != nullptr) {
        env->ReleaseStringUTFChars(path, path_utf);
    }
}

extern "C" __attribute__((visibility("default"))) void Java_io_github_ewj3drecomp_EWJ3DActivity_nativeOnFileDialogMultipleResult(
    JNIEnv* env,
    jclass,
    jboolean success,
    jobjectArray paths) {
    const jsize count = (success && paths != nullptr) ? env->GetArrayLength(paths) : 0;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "multi file dialog result: success=%d count=%d", success ? 1 : 0, (int)count);

    std::vector<jstring> jstrings(count);
    std::vector<const char*> utf(count);
    for (jsize i = 0; i < count; i++) {
        jstrings[i] = static_cast<jstring>(env->GetObjectArrayElement(paths, i));
        utf[i] = jstrings[i] != nullptr ? env->GetStringUTFChars(jstrings[i], nullptr) : nullptr;
    }

    recompui::file::android_deliver_file_dialog_multiple_result(success, utf.data(), (size_t)count);

    for (jsize i = 0; i < count; i++) {
        if (utf[i] != nullptr) {
            env->ReleaseStringUTFChars(jstrings[i], utf[i]);
        }
        if (jstrings[i] != nullptr) {
            env->DeleteLocalRef(jstrings[i]);
        }
    }
}
