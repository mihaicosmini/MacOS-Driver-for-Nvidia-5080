// The functions of plugin/nvmtl_air_groups.h on the card against the same thing worked out on the CPU: with full SIMD-groups,
// with a last one that is partly filled, and under an `if` that only some threads take. Needs the driver and a card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_group_functions.m -o /tmp/g && /tmp/g
// NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one.
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <math.h>
static id<MTLDevice> device(void) {
    const char *p = getenv("NM_TEST_PLUGIN"); if (!p) return MTLCreateSystemDefaultDevice();
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); exit(3); }
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    return ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
}
typedef struct { float in, out; uint32_t lane, group, quad, active; } rec;
enum { PROD, INCL, EXCL, SROT, QROT, QMIN, QMAX, QPROD, QISUM, QESUM, QSUM, QFIRST };
static int failed, total;
static void check(id<MTLDevice> d, NSString *type, int op, int split, int n) {
    static NSString *const call[] = { @"simd_product(x)", @"simd_prefix_inclusive_product(x)", @"simd_prefix_exclusive_product(x)", @"simd_shuffle_rotate_up(x,ushort(3))",
        @"quad_shuffle_rotate_up(x,ushort(1))", @"quad_min(x)", @"quad_max(x)", @"quad_product(x)", @"quad_prefix_inclusive_sum(x)",
        @"quad_prefix_exclusive_sum(x)", @"quad_sum(x)", @"quad_broadcast_first(x)" };
    const BOOL vec = [type hasSuffix:@"3"];
    NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal; struct R{float in,out;uint lane,group,quad,active;};"
        "kernel void k(device R*r[[buffer(0)]],uint i[[thread_position_in_grid]],uint l[[thread_index_in_simdgroup]],uint g[[simdgroup_index_in_threadgroup]],uint q[[threadgroup_position_in_grid]],uint w[[thread_position_in_threadgroup]]){"
        "typedef %@ T;T x=T(%@);r[i].lane=l;r[i].group=q*64+g;r[i].quad=q*64+w/4;r[i].active=0;if(%s){T y=%@;r[i].out=float(y%@);r[i].active=1;}}",
        type, vec ? @"r[i].in,1,2" : @"r[i].in", split ? "(l*7+g)%3!=0" : "true", call[op], vec ? @".x" : @""];
    NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:s options:nil error:&e];
    id<MTLFunction> f = [l newFunctionWithName:@"k"]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil;
    char what[96]; snprintf(what, sizeof what, "%s %s, %d threads%s", type.UTF8String, call[op].UTF8String, n, split ? ", some of them" : ""); total++;
    if (!p) { failed++; printf("FAIL %s: %.150s\n", what, e.localizedDescription.UTF8String); return; }
    id<MTLBuffer> b = [d newBufferWithLength:(NSUInteger)n * sizeof(rec) options:0]; rec *r = b.contents; const BOOL fl = [type hasPrefix:@"f"] || [type hasPrefix:@"h"];
    for (int i = 0; i < n; i++) r[i] = (rec){ op >= SROT && op != QPROD ? (fl ? (float)(i * 37 % 101 - 50) : (float)(i * 37 % 101)) : fl ? (float[]){ 1, 2, .5f, -1, 1, 1 }[i * 5 % 6] : (float[]){ 1, 2, 1, 3, 1 }[i * 3 % 5], -999, 0, 0, 0, 0 };
    id<MTLCommandBuffer> c = [[d newCommandQueue] commandBuffer]; id<MTLComputeCommandEncoder> k = [c computeCommandEncoder];
    [k setComputePipelineState:p]; [k setBuffer:b offset:0 atIndex:0]; [k dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [k endEncoding]; [c commit]; [c waitUntilCompleted];
    if (c.error) { failed++; printf("FAIL %s: GPU error\n", what); return; }
    const int size = (int)p.threadExecutionWidth, bits = [type hasPrefix:@"uchar"] ? 8 : [type containsString:@"short"] ? 16 : 0; int bad = 0; char first[120] = "";
    for (int i = 0; i < n; i++) if (r[i].active) {
        double w = op >= QISUM && op <= QSUM ? 0 : op == QMIN ? INFINITY : op == QMAX ? -INFINITY : 1; BOOL known = op < QMIN || op >= QPROD; const uint32_t src = (r[i].lane + (uint32_t)size - 3) % (uint32_t)size; uint64_t m = op >= QISUM ? 0 : 1;
        for (int j = 0; j < n; j++) if (r[j].active) {
            const BOOL sg = r[j].group == r[i].group, qd = r[j].quad == r[i].quad; const int64_t v = (int64_t)r[j].in;
            if (op == PROD && sg) { w *= r[j].in; m *= (uint64_t)v; } if (op == INCL && sg && j <= i) { w *= r[j].in; m *= (uint64_t)v; } if (op == EXCL && sg && j < i) { w *= r[j].in; m *= (uint64_t)v; }
            if (op == QPROD && qd) { w *= r[j].in; m *= (uint64_t)v; } if (qd && (op == QSUM || (op == QISUM && j <= i) || (op == QESUM && j < i))) { w += r[j].in; m += (uint64_t)v; }
            if (op == QMIN && qd) { w = fmin(w, r[j].in); known = YES; } if (op == QMAX && qd) { w = fmax(w, r[j].in); known = YES; }
        }
        if ((op <= EXCL || (op >= QPROD && op <= QSUM)) && !fl) w = bits ? (double)(m & ((1u << bits) - 1)) : (double)(float)(int32_t)m;
        if (op == SROT) { known = NO; for (int j = 0; j < n; j++) if (r[j].active && r[j].group == r[i].group && r[j].lane == src) { w = r[j].in; known = YES; } }   // an inactive source is undefined
        if (op == QROT) { const int j = (i & ~3) + ((i + 3) & 3); known = j < n && r[j].active; if (known) w = r[j].in; }
        if (op == QFIRST) { const int j = i & ~3; known = r[j].active; w = r[j].in; }
        if (known && r[i].out != (float)w && !bad++) snprintf(first, sizeof first, "thread %d got %g want %g", i, r[i].out, w);
    }
    if (bad) { failed++; printf("FAIL %s: %d wrong, %s\n", what, bad, first); }
}
static void atomics(id<MTLDevice> d) {
    NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;"
        "kernel void x(device atomic_float*a[[buffer(0)]],device float*o[[buffer(1)]],uint i[[thread_position_in_grid]]){o[i]=atomic_exchange_explicit(a,float(i)+.5f,memory_order_relaxed);}"
        "kernel void s(device atomic_float*a[[buffer(0)]],device float*o[[buffer(1)]],uint i[[thread_position_in_grid]]){atomic_store_explicit(a+1,2.5f,memory_order_relaxed);o[i]=float(i)+atomic_load_explicit(a+2,memory_order_relaxed);if(i==0)atomic_store_explicit(a,-1.5f,memory_order_relaxed);}"
        "kernel void c(device atomic_float*a[[buffer(0)]],device float*o[[buffer(1)]],uint i[[thread_position_in_grid]]){float v=atomic_load_explicit(a,memory_order_relaxed);while(!atomic_compare_exchange_weak_explicit(a,&v,v+1.f,memory_order_relaxed,memory_order_relaxed));o[i]=v;}" options:nil error:&e];
    for (NSString *n in @[ @"x", @"s", @"c" ]) {
        total++; id<MTLComputePipelineState> p = [d newComputePipelineStateWithFunction:[l newFunctionWithName:n] error:&e]; const int N = 1000;
        if (!p) { failed++; printf("FAIL atomic_float %s: %.150s\n", n.UTF8String, e.localizedDescription.UTF8String); continue; }
        id<MTLBuffer> a = [d newBufferWithLength:16 options:0], o = [d newBufferWithLength:N * 4 options:0]; float *v = a.contents, *r = o.contents; v[0] = [n isEqual:@"x"] ? -1.5f : 0; v[2] = .5f;
        id<MTLCommandBuffer> c = [[d newCommandQueue] commandBuffer]; id<MTLComputeCommandEncoder> k = [c computeCommandEncoder]; [k setComputePipelineState:p]; [k setBuffer:a offset:0 atIndex:0]; [k setBuffer:o offset:0 atIndex:1];
        [k dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [k endEncoding]; [c commit]; [c waitUntilCompleted];
        double got = v[0], want = [n isEqual:@"c"] ? 0 : -1.5; for (int i = 0; i < N; i++) { got += r[i]; want += [n isEqual:@"c"] ? i : i + .5; }   // every value is handed on exactly once
        if ([n isEqual:@"c"]) want += N;
        if (c.error || got != want || ([n isEqual:@"s"] && v[1] != 2.5f)) { failed++; printf("FAIL atomic_float %s: sum %g want %g\n", n.UTF8String, got, want); }
    }
}
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); atomics(d);
    for (NSString *t in @[ @"float", @"half", @"int", @"ushort", @"uchar", @"float3", @"int3", @"half3" ]) for (int op = PROD; op <= QFIRST; op++) {
        for (int split = 0; split < 2; split++) for (NSNumber *n in @[ @256, @77 ]) @autoreleasepool { check(d, t, op, split, n.intValue); }
    }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
