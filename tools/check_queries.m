// The queries of plugin/nvmtl_air_queries.h on the card. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_queries.m -o /tmp/q && /tmp/q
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
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); int failed = 0; enum { N = 77 }; NSError *e = nil;
    MTLTextureDescriptor *t = [MTLTextureDescriptor new]; t.pixelFormat = MTLPixelFormatDepth32Float; t.width = t.height = 8; t.storageMode = MTLStorageModePrivate; t.usage = MTLTextureUsageShaderRead;
    t.textureType = MTLTextureType2DArray; t.arrayLength = 5; id<MTLTexture> a = [d newTextureWithDescriptor:t]; t.textureType = MTLTextureTypeCubeArray; t.arrayLength = 3; id<MTLTexture> c = [d newTextureWithDescriptor:t];
    static const char *const body[] = { "o[i].v=t.get_array_size();", "o[i].v=c.get_array_size();", "o[i].v=t.get_array_size()*10+u.get_array_size();", "if(l%3!=1)o[i].v=uint(ulong(simd_vote::vote_t(simd_active_threads_mask())));",
        "if(l%3!=1)o[i].v=simd_ballot(l%3!=2).all()*2+simd_ballot(l%3!=2).any();", "if(l%3!=1)o[i].v=simd_ballot(l%3!=1).all()*2+simd_ballot(l>99).any();" };
    for (int k = 0; k < 6; k++) {
        NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal; struct R{uint v,g;};kernel void k(device R*o[[buffer(0)]],depth2d_array<float>t[[texture(0)]],depthcube_array<float>c[[texture(1)]],texture2d_array<float>u[[texture(2)]],"
            "uint i[[thread_position_in_grid]],uint l[[thread_index_in_simdgroup]],uint g[[simdgroup_index_in_threadgroup]],uint q[[threadgroup_position_in_grid]]){o[i]={99u,(q*8+g)*64+l};%s}", body[k]];
        id<MTLFunction> f = [[d newLibraryWithSource:s options:nil error:&e] newFunctionWithName:@"k"]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil;
        if (!p) { failed++; printf("FAIL %s: %.160s\n", body[k], e.localizedDescription.UTF8String); continue; }
        id<MTLBuffer> b = [d newBufferWithLength:N * 8 options:0]; uint32_t *r = b.contents; id<MTLCommandBuffer> cb = [[d newCommandQueue] commandBuffer]; id<MTLComputeCommandEncoder> x = [cb computeCommandEncoder];
        [x setComputePipelineState:p]; [x setBuffer:b offset:0 atIndex:0]; [x setTexture:a atIndex:0]; [x setTexture:c atIndex:1]; [x setTexture:a atIndex:2];
        [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [x endEncoding]; [cb commit]; [cb waitUntilCompleted]; int bad = cb.error != nil;
        for (int i = 0; i < N && !bad; i++) {
            const uint32_t lane = r[i * 2 + 1] % 64; uint32_t mask = 0, two = 0, w = 99;
            for (int j = 0; j < N; j++) if (r[j * 2 + 1] / 64 == r[i * 2 + 1] / 64 && r[j * 2 + 1] % 64 % 3 != 1) { mask |= 1u << r[j * 2 + 1] % 64; two |= r[j * 2 + 1] % 64 % 3 == 2; }
            if (k == 0) w = 5; else if (k == 1) w = 3; else if (k == 2) w = 55; else if (lane % 3 != 1) w = k == 3 ? mask : k == 4 ? (two ? 1 : 3) : 2;
            if (r[i * 2] != w) { bad = 1; printf("     thread %d got %u want %u\n", i, r[i * 2], w); }
        }
        if (bad) { failed++; printf("FAIL %s\n", body[k]); }
    }
    printf("6 checks, %d failed\n", failed); return failed != 0;
} }
