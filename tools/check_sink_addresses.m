// Loops with a `break` behind an `if` each: does the card give what the same loops give on the processor?
// clang -fobjc-arc -O1 tools/check_sink_addresses.m -o /tmp/c -framework Metal -framework Foundation -framework IOKit
// NVMTL_PROCESS_ENV=1 NVMTL_SPVCACHE_OFF=1 NM_TEST_PLUGIN=<NVMTLDriver binary> /tmp/c     (without NM_TEST_PLUGIN: the installed driver)
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
static id<MTLDevice> device(void) {
    const char *p = getenv("NM_TEST_PLUGIN");
    if (!p) return MTLCreateSystemDefaultDevice();
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); exit(3); }
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    return ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
}
typedef unsigned char uchar;
typedef unsigned int uint;
enum { THREADS = 4096, CELL = 81 };
// Each thread owns a square of 9 x 9 and walks from its middle, so no thread sees what another wrote.
#define STEP(n, d, limit, index) if (dir == d) { int m = min(limit, ext); \
    for (uint i = 1; i <= (uint)m; i++) { uchar q = p[index]; if (q && (q >> 1) - 16 <= (int)i) break; p[index] = (uchar)(i * 2 + 32 + n); } }
#define BODY STEP(0, 2, x, at - i) STEP(1, 4, y, at - i * pitch) STEP(2, 8, pitch - 1 - x, at + i) STEP(3, 16, pitch - 1 - y, at + i * pitch)
static void processor(uchar *cells, int t, int dir, int ext, int loops) {
    const int pitch = 9;
#define min(a, b) ((a) < (b) ? (a) : (b))
    uchar *p = cells; const int x = 4, y = 4, at = t * CELL + 40;
    if (loops == 3) { STEP(0, 2, x, at - i) STEP(1, 4, y, at - i * pitch) STEP(2, 8, pitch - 1 - x, at + i) }
    else { BODY }
#undef min
}
#define S_(x) #x
#define S(x) S_(x)
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); NSError *e = nil; int failed = 0;
    NSString *head = @"#include <metal_stdlib>\nusing namespace metal;\nconstant int fc [[function_constant(0)]];\n"
        "#define ARGS device uchar *p [[buffer(0)]], constant int *v [[buffer(1)]], uint t [[thread_position_in_grid]]\n"
        "#define SET int dir = v[0], ext = v[1]; const int x = v[2], y = v[2], pitch = v[3], at = int(t) * 81 + 40;\n";
    NSString *three = @S(STEP(0, 2, x, at - i) STEP(1, 4, y, at - i * pitch) STEP(2, 8, pitch - 1 - x, at + i)), *four = @S(BODY);
    NSString *src = [NSString stringWithFormat:@"%@kernel void three(ARGS) { SET %@ }\nkernel void four(ARGS) { SET %@ }\n"
        "kernel void constants(ARGS) { SET ext = min(ext, fc); %@ }\n", head, three, four, four];
    id<MTLLibrary> l = [d newLibraryWithSource:src options:nil error:&e];
    if (!l) { printf("library: %s\n", e.localizedDescription.UTF8String); return 2; }
    // The same direction and reach for every thread, as an effect passes them: only then did the refusal show.
    static const int dirs[] = { 2, 4, 8, 16, 0, 5 };
    uchar *start = malloc(THREADS * CELL), *want = malloc(THREADS * CELL);
    srandom(7);
    for (int i = 0; i < THREADS * CELL; i++) start[i] = random() % 3 ? 0 : (uchar)random();
    for (NSString *n in @[@"three", @"four", @"constants"]) {
        int k = 3; MTLFunctionConstantValues *c = [MTLFunctionConstantValues new]; [c setConstantValue:&k type:MTLDataTypeInt atIndex:0];
        id<MTLFunction> f = [n isEqual:@"constants"] ? [l newFunctionWithName:n constantValues:c error:&e] : [l newFunctionWithName:n];
        id<MTLComputePipelineState> ps = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil;
        if (!ps) { printf("FAIL %-10s refused: %s\n", n.UTF8String, e.localizedDescription.UTF8String); failed++; continue; }
        id<MTLCommandQueue> queue = [d newCommandQueue]; int wrong = 0, changed = 0, lost = 0;
        for (int run = 0; run < 36; run++) {
            const int v[4] = { dirs[run / 6], run % 6, 4, 9 };
            id<MTLBuffer> cells = [d newBufferWithBytes:start length:THREADS * CELL options:0];
            id<MTLCommandBuffer> cb = [queue commandBuffer]; id<MTLComputeCommandEncoder> en = [cb computeCommandEncoder];
            [en setComputePipelineState:ps]; [en setBuffer:cells offset:0 atIndex:0]; [en setBytes:v length:sizeof v atIndex:1];
            [en dispatchThreads:MTLSizeMake(THREADS, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)]; [en endEncoding]; [cb commit]; [cb waitUntilCompleted];
            memcpy(want, start, THREADS * CELL);
            for (int t = 0; t < THREADS; t++) processor(want, t, v[0], [n isEqual:@"constants"] && v[1] > 3 ? 3 : v[1], [n isEqual:@"three"] ? 3 : 4);
            const uchar *got = cells.contents; lost += cb.error != nil;
            for (int i = 0; i < THREADS * CELL; i++) { wrong += got[i] != want[i]; changed += want[i] != start[i]; }
        }
        const int ok = !wrong && changed && !lost; failed += !ok;
        printf("%s %-10s 36 runs, %d bytes written, %d wrong, %d command buffers failed\n", ok ? "ok  " : "FAIL", n.UTF8String, changed, wrong, lost);
    }
    printf("%d failed\n", failed); return failed != 0;
} }
