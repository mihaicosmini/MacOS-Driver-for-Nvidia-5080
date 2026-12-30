// Functions specialized with many constants, on the card: every value arrives, and none of Metal's value objects is left
// behind. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_function_constants.m -o /tmp/fc && MallocScribble=1 /tmp/fc
// NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one.
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <stdatomic.h>
static id<MTLDevice> device(void) {
    const char *p = getenv("NM_TEST_PLUGIN"); if (!p) return MTLCreateSystemDefaultDevice();
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); exit(3); }
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    return ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
}
static atomic_long made, freed;
static void count(const char *name, const char *with) {
    Class c = objc_getClass(name); SEL is = sel_registerName(with), ds = sel_registerName("dealloc"); Method i = class_getInstanceMethod(c, is), d = class_getInstanceMethod(c, ds);
    if (!i || !d) { printf("%s has changed\n", name); exit(2); }
    id (*wasInit)(id, SEL, const void *, NSUInteger, uintptr_t) = (void *)method_getImplementation(i); void (*wasDealloc)(id, SEL) = (void *)method_getImplementation(d);
    method_setImplementation(i, imp_implementationWithBlock(^id(__unsafe_unretained id o, const void *v, NSUInteger t, uintptr_t k) { made++; return wasInit(o, is, v, t, k); }));
    method_setImplementation(d, imp_implementationWithBlock(^(__unsafe_unretained id o) { freed++; wasDealloc(o, ds); }));
}
enum { C = 64, ROUNDS = 12 };
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); NSError *e = nil; int failed = 0;
    count("MTLIndexedConstantValue", "initWithValue:type:index:"); count("MTLNamedConstantValue", "initWithValue:type:name:");
    NSMutableString *s = [@"#include <metal_stdlib>\nusing namespace metal;\n" mutableCopy], *b = [NSMutableString new];
    for (int k = 0; k < C; k++) { [s appendFormat:@"constant int c%d [[function_constant(%d)]];\n", k, k]; [b appendFormat:@"o[%d]=c%d;", k, k]; }
    [s appendFormat:@"kernel void k(device int *o [[buffer(0)]]) { %@ }\n", b];
    id<MTLLibrary> l = [d newLibraryWithSource:s options:nil error:&e]; if (!l) { printf("FAIL library: %s\n", e.localizedDescription.UTF8String); return 1; }
    id<MTLCommandQueue> q = [d newCommandQueue]; const int seed = getpid() * 1000;   // new values each run, so nothing comes from a cache
    for (int way = 0; way < 3; way++) for (int n = 0; n < ROUNDS; n++) @autoreleasepool {   // by index, by name, half and half
        MTLFunctionConstantValues *v = [MTLFunctionConstantValues new];
        for (int k = 0; k < C; k++) { int x = seed + way * 100000 + n * 1000 + k; if (way == 1 || (way == 2 && k % 2)) [v setConstantValue:&x type:MTLDataTypeInt withName:[NSString stringWithFormat:@"c%d", k]]; else [v setConstantValue:&x type:MTLDataTypeInt atIndex:k]; }
        id<MTLFunction> f = [l newFunctionWithName:@"k" constantValues:v error:&e]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil;
        if (!p) { failed++; printf("FAIL way %d: %.200s\n", way, e.localizedDescription.UTF8String); continue; }
        id<MTLBuffer> o = [d newBufferWithLength:C * 4 options:0]; id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLComputeCommandEncoder> x = [cb computeCommandEncoder];
        [x setComputePipelineState:p]; [x setBuffer:o offset:0 atIndex:0]; [x dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)]; [x endEncoding]; [cb commit]; [cb waitUntilCompleted];
        int wrong = cb.error != nil; for (int k = 0; k < C; k++) wrong += ((int *)o.contents)[k] != seed + way * 100000 + n * 1000 + k;
        if (wrong) { failed++; printf("FAIL way %d round %d: %d wrong\n", way, n, wrong); }
    }
    const long left = made - freed; if (left || !made) { failed++; printf("FAIL %ld of %ld value objects left behind\n", left, (long)made); }
    printf("%d functions of %d constants, %ld value objects, %d failed\n", 3 * ROUNDS, C, (long)made, failed); return failed != 0;
} }
