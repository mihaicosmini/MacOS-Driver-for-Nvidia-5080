/* nvmtl-air-dis -S <in.air> -o <out.ll>: print a Metal AIR bitcode module as LLVM assembly.
 *
 * The plugin decodes AIR in process with the LLVM library it ships (air-runtime/libLLVM.dylib, upstream LLVM). When that
 * is not possible (a library over the in-process size cap, or a reader the plugin could not load), it runs this tool, so
 * a malformed module costs a failed translation instead of the app. It uses the same upstream library, found next to
 * this executable, and therefore prints exactly what the in-process path prints. Arguments are the ones the plugin
 * passes; anything else is refused.
 *
 * nvmtl-air-dis -G <in.ir> <plugin data> <out.air> <out return data>: lower one of Apple's OpenGL functions to AIR with the
 * system's own GL plugin. The plugin does this in process unless the app has another libLLVM in the way. Exit 0 on success, 1 on a parse or write failure, 2 on bad arguments or setup. */
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Out of process the size cap is only a memory bound, far above any shader library a real app ships. */
#define AIR_DIS_MAX_BYTES (1024L * 1024L * 1024L)

static int g_error;
static int (*p_severity)(void *);
static void on_diagnostic(void *d, void *ctx) { (void)ctx; if (p_severity && p_severity(d) == 0) g_error = 1; }

static int library_path(char *out, size_t cap) {
    char exe[PATH_MAX], real[PATH_MAX];
    uint32_t n = sizeof exe;
    if (_NSGetExecutablePath(exe, &n) != 0 || !realpath(exe, real)) return -1;
    char *slash = strrchr(real, '/');
    if (!slash) return -1;
    *slash = 0;
    return snprintf(out, cap, "%s/air-runtime/libLLVM.dylib", real) < (int)cap ? 0 : -1;
}

/* The whole file at path (malloc'd, never NULL for an empty one), or NULL. */
static void *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    struct stat st;
    char *p = NULL;
    if (f && !fstat(fileno(f), &st) && S_ISREG(st.st_mode) && st.st_size <= AIR_DIS_MAX_BYTES && (p = malloc((size_t)st.st_size + 1))) {
        *n = fread(p, 1, (size_t)st.st_size, f);
        if (*n != (size_t)st.st_size) { free(p); p = NULL; }
    }
    if (f) fclose(f);
    return p;
}
static int write_file(const char *path, const void *p, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    const size_t done = n ? fwrite(p, 1, n, f) : 0;
    return fclose(f) || done != n ? -1 : 0;
}
/* The same calls as nvmtl_gl_lower() in NVMTLGL.m. */
static int lower_gl(char **a) {
    void *llvm = dlopen("/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions/32023/Libraries/libLLVM.dylib", RTLD_NOW | RTLD_LOCAL);
    void *plug = llvm ? dlopen("/System/Library/Extensions/AppleMetalOpenGLRenderer.bundle/Contents/PlugIns/libGLDPlugin32023.dylib", RTLD_NOW | RTLD_LOCAL) : NULL;
    if (!plug) { fprintf(stderr, "%s\n", dlerror()); return 2; }
    void *(*ctx_create)(void) = dlsym(llvm, "LLVMContextCreate");
    void *(*write_bc)(void *) = dlsym(llvm, "LLVMWriteBitcodeToMemoryBuffer");
    const char *(*buf_start)(void *) = dlsym(llvm, "LLVMGetBufferStart");
    size_t (*buf_size)(void *) = dlsym(llvm, "LLVMGetBufferSize");
    void (*init)(void) = dlsym(plug, "oglCodeGenServiceInitialize");
    void *(*gen)(void *, const void *, size_t, void *, size_t, void **, size_t *) = dlsym(plug, "oglCodeGenServiceGenerateIRWithPluginDataAndPluginReturnData");
    if (!ctx_create || !write_bc || !buf_start || !buf_size || !init || !gen) { fprintf(stderr, "the GL plugin lacks a required entry point\n"); return 2; }
    size_t irn = 0, pdn = 0, retn = 0;
    void *ir = read_file(a[0], &irn), *pd = read_file(a[1], &pdn), *ret = NULL;
    if (!ir || !pd || !irn) { fprintf(stderr, "cannot read %s or %s\n", a[0], a[1]); return 1; }
    init();
    void *module = gen(ctx_create(), ir, irn, pd, pdn, &ret, &retn), *buf = module ? write_bc(module) : NULL;
    if (!buf) { fprintf(stderr, "the GL plugin returned no module\n"); return 1; }
    /* the process ends here, and takes the context, the module and the buffers with it */
    if (write_file(a[3], ret, ret ? retn : 0) || write_file(a[2], buf_start(buf), buf_size(buf))) { fprintf(stderr, "cannot write %s\n", a[2]); remove(a[2]); remove(a[3]); return 1; }
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 6 && !strcmp(argv[1], "-G")) return lower_gl(argv + 2);
    if (argc != 5 || strcmp(argv[1], "-S") || strcmp(argv[3], "-o")) {
        fprintf(stderr, "usage: nvmtl-air-dis -S <in.air> -o <out.ll> | -G <in.ir> <plugin data> <out.air> <out return data>\n");
        return 2;
    }
    const char *in = argv[2], *out = argv[4];
    char lib[PATH_MAX];
    if (library_path(lib, sizeof lib)) { fprintf(stderr, "cannot locate air-runtime\n"); return 2; }
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "%s\n", dlerror()); return 2; }
    void *(*ctx_create)(void) = dlsym(h, "LLVMContextCreate");
    void (*ctx_dispose)(void *) = dlsym(h, "LLVMContextDispose");
    void (*set_handler)(void *, void (*)(void *, void *), void *) = dlsym(h, "LLVMContextSetDiagnosticHandler");
    void *(*buf_copy)(const char *, size_t, const char *, int) = dlsym(h, "LLVMCreateMemoryBufferWithMemoryRangeCopy");
    void (*buf_dispose)(void *) = dlsym(h, "LLVMDisposeMemoryBuffer");
    int (*parse)(void *, void *, void **) = dlsym(h, "LLVMParseBitcodeInContext2");
    int (*print)(void *, const char *, char **) = dlsym(h, "LLVMPrintModuleToFile");
    void (*mod_dispose)(void *) = dlsym(h, "LLVMDisposeModule");
    void (*msg_dispose)(char *) = dlsym(h, "LLVMDisposeMessage");
    p_severity = dlsym(h, "LLVMGetDiagInfoSeverity");
    if (!ctx_create || !ctx_dispose || !set_handler || !buf_copy || !buf_dispose || !parse || !print || !mod_dispose || !msg_dispose) {
        fprintf(stderr, "air-runtime lacks a required LLVM entry point\n");
        return 2;
    }
    FILE *f = fopen(in, "rb");
    struct stat st;
    if (!f || fstat(fileno(f), &st) || !S_ISREG(st.st_mode) || st.st_size < 4 || st.st_size > AIR_DIS_MAX_BYTES) {
        fprintf(stderr, "cannot read %s as a bitcode file\n", in);
        if (f) fclose(f);
        return 1;
    }
    char *bytes = malloc((size_t)st.st_size);
    size_t got = bytes ? fread(bytes, 1, (size_t)st.st_size, f) : 0;
    fclose(f);
    if (got != (size_t)st.st_size) { fprintf(stderr, "short read on %s\n", in); free(bytes); return 1; }

    void *ctx = ctx_create();
    set_handler(ctx, on_diagnostic, NULL);
    void *buf = buf_copy(bytes, got, "nvmtl-air", 0), *module = NULL;
    free(bytes);
    int rc = 1;
    g_error = 0;
    if (buf && !parse(ctx, buf, &module) && module && !g_error) {
        char *msg = NULL;
        if (print(module, out, &msg) == 0) rc = 0;
        else fprintf(stderr, "cannot write %s: %s\n", out, msg ? msg : "?");
        if (msg) msg_dispose(msg);
    } else {
        fprintf(stderr, "%s is not a bitcode module this LLVM can read\n", in);
    }
    if (module) mod_dispose(module);
    if (buf) buf_dispose(buf);   /* LLVMParseBitcodeInContext2 copies what it needs; the buffer stays ours */
    ctx_dispose(ctx);
    if (rc) remove(out);
    return rc;
}
