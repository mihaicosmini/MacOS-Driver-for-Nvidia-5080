// Buffer addresses as numbers: distances between pointers, low bits, and pointers a shader writes to memory. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_buffer_addresses.m -o /tmp/a && /tmp/a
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
enum { N = 16 };
static const struct { const char *body; uint64_t (^want)(uint64_t i, uint64_t o, uint64_t k); } test[] = {
    { "r[i]=ulong((o+i*5+3)-o);", ^(uint64_t i, uint64_t o, uint64_t k) { return i * 5 + 3; } },
    { "r[i]=ulong((char)((o+3)-(o+i)));", ^(uint64_t i, uint64_t o, uint64_t k) { return 3 - i; } },
    { "device T*t=(device T*)o;r[i]=ulong((device char*)&t[i].c[2]-(device char*)t);", ^(uint64_t i, uint64_t o, uint64_t k) { return i * 64 + 36; } },
    { "device T*t=(device T*)o;r[i]=ulong((device char*)&t[1].m[i&1]-(device char*)t);", ^(uint64_t i, uint64_t o, uint64_t k) { return 64 + 40 + (i & 1) * 8; } },
    { "device uint*q=o;while(*q<i*2)q++;r[i]=ulong(q-o);", ^(uint64_t i, uint64_t o, uint64_t k) { return i * 2; } },
    { "device uint*q=i&1?o+i:o+20;r[i]=ulong(q-o);", ^(uint64_t i, uint64_t o, uint64_t k) { return i & 1 ? i : 20; } },
    { "constant uint*q=k+31;while(q>k&&*q==0)q-=2;r[i]=ulong(k+40-q);", ^(uint64_t i, uint64_t o, uint64_t k) { return (uint64_t)41; } },
    { "uint n=0;for(device uint*q=o,*e=o+i;q<e;q+=2)n+=*q;r[i]=n;", ^(uint64_t i, uint64_t o, uint64_t k) { uint64_t n = 0; for (uint64_t j = 0; j < i; j += 2) n += j; return n; } },
    { "device uint*a=o+(i*5&15),*b=o+8;r[i]=(a<b)+(a<=b)*2+(a>b)*4+(a>=b)*8;", ^(uint64_t i, uint64_t o, uint64_t k) { uint64_t a = i * 5 & 15; return (uint64_t)((a < 8) + (a <= 8) * 2 + (a > 8) * 4 + (a >= 8) * 8); } },
    { "device T*t=(device T*)o,*q=t;for(uint j=0;j<i;j++)q=q->a==j*16?q+1:q+2;r[i]=ulong(q-t);", ^(uint64_t i, uint64_t o, uint64_t k) { return i; } },
    { "r[i]=(ulong)(o+i)&15;", ^(uint64_t i, uint64_t o, uint64_t k) { return i * 4 & 15; } },
    { "r[i]=(ulong)(o+i*3);", ^(uint64_t i, uint64_t o, uint64_t k) { return o + i * 12; } },
    { "r[i]=(ulong)o;", ^(uint64_t i, uint64_t o, uint64_t k) { return o; } },
    { "r[i]=(ulong)(o+i)+1;", ^(uint64_t i, uint64_t o, uint64_t k) { return o + i * 4 + 1; } },
    { "r[i]=(ulong)k+k[i]*0;", ^(uint64_t i, uint64_t o, uint64_t k) { return k; } },
    { "((device P*)r)[i].p=o+i*7;", ^(uint64_t i, uint64_t o, uint64_t k) { return o + i * 28; } },
    { "((device P*)r)[i].p=o+o[i];", ^(uint64_t i, uint64_t o, uint64_t k) { return o + i * 4; } },
    { "((device Q*)r)[i].p=k+i+o[0]*k[3];", ^(uint64_t i, uint64_t o, uint64_t k) { return k + i * 4; } },
};
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0; NSError *e = nil;
    id<MTLBuffer> r = [d newBufferWithLength:N * 8 options:0], o = [d newBufferWithLength:8192 options:0], k = [d newBufferWithLength:256 options:0]; for (int i = 0; i < 2048; i++) ((uint32_t *)o.contents)[i] = i;
    for (size_t j = 0; j < sizeof test / sizeof *test; j++) {
        for (int off = 0; off < 2; off++) {
            NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;struct T{uint a;float3 b;ushort c[4];half4 m[2];};struct P{device uint*p;};struct Q{constant uint*p;};"
                "kernel void f(device ulong*r[[buffer(0)]],device uint*o[[buffer(1)]],constant uint*k[[buffer(2)]],uint i[[thread_position_in_grid]]){%s}", test[j].body];
            id<MTLFunction> f = [[d newLibraryWithSource:s options:nil error:&e] newFunctionWithName:@"f"]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil; total++;
            if (!p) { failed++; printf("FAIL %s: %.160s\n", test[j].body, e.localizedDescription.UTF8String); continue; }
            memset(r.contents, 0xEE, N * 8); id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; [x setComputePipelineState:p];
            [x setBuffer:r offset:0 atIndex:0]; [x setBuffer:o offset:0 atIndex:1]; [x setBuffer:k offset:off * 128 atIndex:2]; [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(N, 1, 1)]; [x endEncoding]; [c commit]; [c waitUntilCompleted];
            const uint64_t *v = r.contents; int bad = c.error != nil;
            for (int i = 0; i < N && !bad; i++) { uint64_t w = test[j].want(i, o.gpuAddress, k.gpuAddress + off * 128); if (v[i] != w) { bad = 1; printf("     %d got %llx want %llx\n", i, v[i], w); } }
            if (bad) { failed++; printf("FAIL %s\n", test[j].body); }
        }
    }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
