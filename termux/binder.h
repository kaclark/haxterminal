// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <dlfcn.h>
#include <stdbool.h>

// Native Termux processes may have no Binder workers to service MediaCodec
// buffer callbacks. Keep the NDK library loaded for the lifetime of the pool.
static inline bool start_codec_binder(void) {
    void *lib = dlopen("libbinder_ndk.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    void (*start)(void) = dlsym(lib, "ABinderProcess_startThreadPool");
    if (!start) {
        dlclose(lib);
        return false;
    }
    start();
    return true;
}
