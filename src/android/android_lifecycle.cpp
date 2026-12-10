#include <android/log.h>
#include <jni.h>

// Android lifecycle glue between EWJ3DActivity (Java) and the native side.
// Based on HarvestMoon64Recomp's Android port (GPL-3.0), without its touch controller and
// second-screen parts.

namespace {
constexpr const char* kLogTag = "EWJ3DActivity";
}

// Provided by plume (built with __ANDROID__ && PLUME_SDL_VULKAN_ENABLED): gates swapchain
// creation/resize on the Android surface actually existing. ready=0 blocks the caller until the
// render thread is out of every Vulkan call that touches the surface (bounded to half a second).
extern "C" void plume_set_android_surface_ready(int ready);

extern "C" __attribute__((visibility("default"))) void Java_io_github_ewj3drecomp_EWJ3DActivity_nativeSetAndroidSurfaceReady(
    JNIEnv*,
    jclass,
    jboolean ready) {
    __android_log_print(ANDROID_LOG_VERBOSE, kLogTag, "surface ready=%d", ready ? 1 : 0);
    plume_set_android_surface_ready(ready ? 1 : 0);
}

// src/main/main.cpp
extern "C" void ewj3d_audio_set_active(bool active);

// Quiet the audio device while the app is not in the foreground: the audio path queues samples from
// the game thread, so a backgrounded app would otherwise leave the AudioTrack repeating its last buffer.
extern "C" __attribute__((visibility("default"))) void Java_io_github_ewj3drecomp_EWJ3DActivity_nativeSetAppAudioActive(
    JNIEnv* /*env*/, jclass /*clazz*/, jboolean active) {
    ewj3d_audio_set_active(active != JNI_FALSE);
}
