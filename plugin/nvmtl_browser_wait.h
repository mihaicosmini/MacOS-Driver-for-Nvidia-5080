#pragma once
// Chromium and Electron applications draw in a helper started with --type=gpu-process: small submissions, every frame,
// for as long as the application is open. NVK waits for a submission by polling in every process but WindowServer (it
// spins for the first millisecond), so such a helper keeps a CPU core busy for as long as the GPU works on its frame. The
// event wait NVK already has (docs/EVENT-WAIT.md) sleeps instead. It stays off elsewhere: a benchmark or a game
// that waits on heavy work loses a few percent to late wakes.
//
// A value from the process or from nvrm610.conf wins, and NVMTL_APP_PROFILE=0 turns this off with the other profiles.
#include <crt_externs.h>
#include <string.h>
static inline int nvmtl_is_browser_gpu_process(int argc, char *const *argv) {
    for (int i = 1; argv && i < argc && argv[i]; i++) if (!strcmp(argv[i], "--type=gpu-process")) return 1;
    return 0;
}
static inline int nvmtl_browser_wait_wanted(int argc, char *const *argv, const char *set, const char *profiles) {
    return !set && !(profiles && !strcmp(profiles, "0")) && nvmtl_is_browser_gpu_process(argc, argv);
}
