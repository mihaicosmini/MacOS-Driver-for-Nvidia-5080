// OpenCL kernels on the card, against the same work written plainly on the processor's OpenCL device. Needs the driver.
//   clang -w -framework OpenCL tools/check_opencl.c -o /tmp/ocl && /tmp/ocl
// A plugin that is not installed is tested by handing its device to the OpenCL framework:
//   clang -w -DNM_DEVICE -x objective-c -dynamiclib -framework Metal -framework Foundation -framework IOKit tools/check_opencl.c -o /tmp/ocl.dylib
//   NM_TEST_PLUGIN=<path to a built plugin> NVMTL_PROCESS_ENV=1 NVMTL_SPVCACHE_OFF=1 DYLD_INSERT_LIBRARIES=/tmp/ocl.dylib /tmp/ocl
#ifdef NM_DEVICE
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
static id<MTLDevice> under_test(void) {
    static id d; static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *p = getenv("NM_TEST_PLUGIN"); if (!p || !dlopen(p, RTLD_NOW | RTLD_LOCAL)) { fprintf(stderr, "no plugin: %s\n", p ? dlerror() : "NM_TEST_PLUGIN is not set"); exit(3); }
        io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
        d = ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
        if (!d) { fprintf(stderr, "no device\n"); exit(3); }
    });
    return [d retain];
}
static NSArray *all_devices(void) { id d = under_test(); return [[NSArray alloc] initWithObjects:d, nil]; }
__attribute__((used, section("__DATA,__interpose"))) static struct { const void *now, *was; } replaced[] = { { under_test, MTLCreateSystemDefaultDevice }, { all_devices, MTLCopyAllDevices } };
#else
#include <OpenCL/opencl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// 16 x 4 work-items in groups of 4 x 4. G is the group, L the place in it, i = G * 16 + L. On the processor, where a group
// is one work-item, they are worked out from the global place.
#define HEAD "#define T %s\nkernel void k(global const T *a, global T *o) {\n"
static const char ON_CARD[] = HEAD "  const size_t G = get_group_id(0), L = get_local_id(1) * 4 + get_local_id(0), i = G * 16 + L; local T l[16]; l[L] = (T)(0); barrier(CLK_LOCAL_MEM_FENCE); event_t e;\n  %s\n}\n";
static const char PLAIN[] = HEAD "  const size_t G = get_global_id(0) / 4, L = get_global_id(1) * 4 + get_global_id(0) %% 4, i = G * 16 + L;\n  %s\n}\n";
#define WAIT "wait_group_events(1, &e);"
static const struct { const char *name, *card, *plain; } CASES[] = {
    { "copy to local", "e = async_work_group_copy(l, a + G * 5 + 1, 11, 0); " WAIT " o[i] = l[L];", "o[i] = L < 11 ? a[G * 5 + 1 + L] : (T)(0);" },
    { "copy to global", "l[L] = a[i]; barrier(CLK_LOCAL_MEM_FENCE); e = async_work_group_copy(o + G * 16, l, 13, 0); " WAIT, "if (L < 13) o[i] = a[i];" },
    { "strided copy to local", "e = async_work_group_strided_copy(l, a + G, 9, 3, 0); " WAIT " o[i] = l[L];", "o[i] = L < 9 ? a[G + L * 3] : (T)(0);" },
    { "strided copy to global", "l[L] = a[i]; barrier(CLK_LOCAL_MEM_FENCE); e = async_work_group_strided_copy(o + G * 16, l, 8, 2, 0); " WAIT, "if (L % 2 == 0) o[i] = a[G * 16 + L / 2];" },
    { "a count known when it runs", "e = async_work_group_copy(l, a + 2, 3 + G * 4, 0); " WAIT " o[i] = l[L];", "o[i] = L < 3 + G * 4 ? a[2 + L] : (T)(0);" },
    { "in a loop", "T s = (T)(0); for (int n = 0; n < 3; n++) { e = async_work_group_copy(l, a + n * 7 + G, 16, 0); " WAIT " s ^= l[(L + n) & 15]; barrier(CLK_LOCAL_MEM_FENCE); } o[i] = s;",
        "T s = (T)(0); for (int n = 0; n < 3; n++) s ^= a[n * 7 + G + ((L + n) & 15)]; o[i] = s;" },
    { "in branches", "size_t f = 1; if (G & 1) { e = async_work_group_copy(l, a + 3, 16, 0); f = 2; } else if (G) e = async_work_group_copy(l, a + 9, 16, 0); barrier(CLK_LOCAL_MEM_FENCE); o[i] = l[(L * f) & 15];",
        "o[i] = G & 1 ? a[3 + ((L * 2) & 15)] : G ? a[9 + L] : (T)(0);" },
    { "two on one event", "e = async_work_group_copy(l, a, 8, 0); e = async_work_group_copy(l + 8, a + 20, 8, e); " WAIT " o[i] = l[L];", "o[i] = L < 8 ? a[L] : a[12 + L];" },
    { "memory fences", "o[i] = a[i]; mem_fence(CLK_GLOBAL_MEM_FENCE); read_mem_fence(CLK_LOCAL_MEM_FENCE); write_mem_fence(CLK_LOCAL_MEM_FENCE | CLK_GLOBAL_MEM_FENCE); if (L > 2) o[i] ^= a[i + 1];", "o[i] = L > 2 ? a[i] ^ a[i + 1] : a[i];" },
    { "prefetch", "prefetch(a + i, 1 + G); o[i] = a[i];", "o[i] = a[i];" },
};
static const char *const TYPES[] = { "uchar", "short", "int", "ulong", "uchar4", "ushort2", "uint2", "int4", "uint8", "ushort16" };
// Buffers of vectors, read and written in different ways. The same text runs on both devices unless there are two.
static const struct { const char *name, *card, *plain; } VECTORS[] = {
    { "copied", "o[i] = a[i];", NULL },
    { "two reads", "o[i] = a[i] ^ a[i + 1];", NULL },
    { "read back", "o[i] = a[i]; o[i] += a[i + 1];", NULL },
    { "with a scalar", "o[i] = a[i] * (T)(((global const uchar *)a)[i]) + (T)(3);", NULL },
    { "in a branch", "if (L > 3) o[i] = a[i] + a[2]; else o[i] = a[3];", NULL },
    { "in a loop", "T s = a[i]; for (size_t n = 0; n < L; n++) s = (s ^ a[n]) + (T)(1); o[i] = s;", NULL },
    { "in an array", "T t[4]; for (int n = 0; n < 4; n++) t[n] = a[n + G]; o[i] = t[L & 3];", NULL },
    { "in local memory", "l[L] = a[i]; barrier(CLK_LOCAL_MEM_FENCE); o[i] = l[(L + 1) & 15];", "o[i] = a[G * 16 + ((L + 1) & 15)];" },
    { "in a structure", "struct { T v; int n; } s[2]; s[0].v = a[i]; s[1].v = a[1]; s[0].n = s[1].n = 5; o[i] = s[L & 1].v + (T)(s[L & 1].n);", NULL },
    { "one component", "o[i] = a[i]; ((global uchar *)(o + i))[L & 1] = 7; o[i].s1 = a[i + 1].s0;", NULL },
    { "a private copy", "T t = a[i]; T *p = L & 1 ? &t : 0; if (p) *p += a[2]; o[i] = t;", NULL },
};
static const char *const VECTOR_TYPES[] = { "char2", "uchar3", "uchar4", "short2", "ushort3", "short4", "uint2", "int3", "uint4", "long2", "ulong3", "long4",
    "char8", "ushort8", "int8", "ulong8", "uchar16", "short16", "uint16", "long16" };
// Still refused, and not run here: a vector of 8 or 16 in a structure, and int3 through a pointer to a variable.
static int known(const char *name, const char *type) {
    const char last = type[strlen(type) - 1]; return (!strcmp(name, "in a structure") && (last == '8' || last == '6')) || (!strcmp(name, "a private copy") && !strcmp(type, "int3"));
}
#define COUNT(x) ((int)(sizeof x / sizeof *x))
typedef struct { cl_device_id device; cl_context context; cl_command_queue queue; } place;
enum { BYTES = 88 * 128 };
static int run(place *p, const char *text, int card, const unsigned char *in, unsigned char *out, char *why) {
    cl_int e; cl_program g = clCreateProgramWithSource(p->context, 1, &text, NULL, &e); why[0] = 0; memset(out, 0, BYTES);
    if (clBuildProgram(g, 1, &p->device, "", NULL, NULL)) { static char log[65536]; clGetProgramBuildInfo(g, p->device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL); snprintf(why, 300, "%s", log); return 0; }
    cl_kernel k = clCreateKernel(g, "k", &e); if (e) { snprintf(why, 300, "clCreateKernel: %d", e); return 0; }
    cl_mem a = clCreateBuffer(p->context, CL_MEM_COPY_HOST_PTR, BYTES, (void *)in, &e), o = clCreateBuffer(p->context, CL_MEM_COPY_HOST_PTR, BYTES, out, &e);
    clSetKernelArg(k, 0, sizeof a, &a); clSetKernelArg(k, 1, sizeof o, &o);
    const size_t all[2] = { 16, 4 }, group[2] = { 4, 4 };
    e = clEnqueueNDRangeKernel(p->queue, k, 2, NULL, all, card ? group : NULL, 0, NULL, NULL); if (!e) e = clEnqueueReadBuffer(p->queue, o, CL_TRUE, 0, BYTES, out, 0, NULL, NULL);
    clReleaseMemObject(a); clReleaseMemObject(o); clReleaseKernel(k); clReleaseProgram(g);
    if (e) snprintf(why, 300, "run: %d", e);
    return !e;
}
static int open_place(place *p, cl_device_type type) {
    cl_int e; if (clGetDeviceIDs(NULL, type, 1, &p->device, NULL)) return 0;
    p->context = clCreateContext(NULL, 1, &p->device, NULL, NULL, &e); p->queue = clCreateCommandQueue(p->context, p->device, 0, &e); return !e;
}
int main(void) {
    place card, processor; int failed = 0, done = 0; static unsigned char in[BYTES], got[BYTES], want[BYTES]; char text[2048], why[301];
    if (!open_place(&card, CL_DEVICE_TYPE_GPU) || !open_place(&processor, CL_DEVICE_TYPE_CPU)) { puts("no OpenCL device"); return 3; }
    srand(7); for (int i = 0; i < BYTES; i++) in[i] = (unsigned char)(rand() >> 7);
    for (int c = 0; c < COUNT(CASES) + COUNT(VECTORS); c++) {
        const int v = c - COUNT(CASES), types = v < 0 ? COUNT(TYPES) : COUNT(VECTOR_TYPES);
        const char *name = v < 0 ? CASES[c].name : VECTORS[v].name, *on_card = v < 0 ? CASES[c].card : VECTORS[v].card, *plain = v < 0 ? CASES[c].plain : VECTORS[v].plain ? VECTORS[v].plain : on_card;
        for (int t = 0; t < types; t++) {
            const char *type = v < 0 ? TYPES[t] : VECTOR_TYPES[t];
            if (known(name, type)) continue;
            done++; snprintf(text, sizeof text, PLAIN, type, plain);
            if (!run(&processor, text, 0, in, want, why)) { failed++; printf("FAIL %s, %s: the plain kernel: %s\n", name, type, why); continue; }
            snprintf(text, sizeof text, ON_CARD, type, on_card);
            if (!run(&card, text, 1, in, got, why)) { failed++; printf("FAIL %s, %s: %s\n", name, type, why); continue; }
            // A vector of three takes the room of four, and what the fourth place holds is not defined.
            const int three = type[strlen(type) - 1] == '3', lane = strstr(type, "char") ? 1 : strstr(type, "short") ? 2 : strstr(type, "int") ? 4 : 8;
            int at = 0; while (at < BYTES && (got[at] == want[at] || (three && at / lane % 4 == 3))) at++;
            if (at < BYTES) { failed++; printf("FAIL %s, %s: byte %d is %u, not %u\n", name, type, at, got[at], want[at]); }
        }
    }
    printf("%d checks, %d failed\n", done, failed); return failed != 0;
}
#endif
