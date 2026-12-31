// Kernel writes to a BGR10A2Unorm texture that is not private: shared, managed, or over an IOSurface, as Preview has for an HDR photo.
// Needs the driver and a card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit -framework IOSurface tools/check_bgr10_writes.m -o /tmp/c && /tmp/c
// NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one.
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurface.h>
#import <objc/message.h>
#include <dlfcn.h>
static id<MTLDevice> device(void) {
    const char *p = getenv("NM_TEST_PLUGIN"); if (!p) return MTLCreateSystemDefaultDevice();
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); exit(3); }
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    return ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
}
// Blue is in the low bits, then green, red and two bits of alpha. No two channels hold the same value, so an exchange shows.
static uint32_t before(unsigned x, unsigned y) { return ((x * 5 + y * 3 + 1) & 1023) | ((x + y * 9 + 300) & 1023) << 10 | ((x * 2 + y + 600) & 1023) << 20 | ((x ^ y) & 3u) << 30; }
static uint32_t written(unsigned x, unsigned y) { return ((x * 3 + 7) & 1023) | ((y * 7 + 400) & 1023) << 10 | ((x + y + 800) & 1023) << 20 | ((x + y) & 3u) << 30; }
static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
    "kernel void half_(texture2d<float, access::write> t [[texture(0)]], uint2 p [[thread_position_in_grid]]) { if (p.x & 1) return;"
    " t.write(float4(float((p.x + p.y + 800) & 1023) / 1023, float((p.y * 7 + 400) & 1023) / 1023, float((p.x * 3 + 7) & 1023) / 1023, float((p.x + p.y) & 3) / 3), p); }\n"
    "kernel void look(texture2d<float> t [[texture(0)]], device uint *o [[buffer(0)]], uint2 p [[thread_position_in_grid]]) { float4 v = t.read(p);"
    " o[p.y * t.get_width() + p.x] = uint(round(v.b * 1023)) | uint(round(v.g * 1023)) << 10 | uint(round(v.r * 1023)) << 20 | uint(round(v.a * 3)) << 30; }";
int main(void) { @autoreleasepool {
    alarm(50); setvbuf(stdout, 0, _IONBF, 0);
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; NSError *e = nil; int failed = 0, total = 0;
    id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
    id<MTLComputePipelineState> w = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"half_"] error:&e], r = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"look"] error:&e];
    if (!w || !r) { printf("no pipeline: %s\n", e.description.UTF8String); return 2; }
    const char *kinds[] = { "shared", "managed", "private", "IOSurface", "IOSurface, usage unknown" };
    const unsigned sizes[][2] = { { 64, 32 }, { 250, 131 }, { 6000, 400 } };
    for (int k = 0; k < 5; k++) for (int s = 0; s < 3; s++) { @autoreleasepool {
        const unsigned W = sizes[s][0], H = sizes[s][1]; const size_t row = ((size_t)W * 4 + 255) & ~255ul; total++;
        MTLTextureDescriptor *x = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGR10A2Unorm width:W height:H mipmapped:NO];
        x.storageMode = k == 1 ? MTLStorageModeManaged : k == 2 ? MTLStorageModePrivate : MTLStorageModeShared; x.usage = k == 4 ? MTLTextureUsageUnknown : MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        id<MTLBuffer> in = [d newBufferWithLength:row * H options:0], out = [d newBufferWithLength:row * H options:0], seen = [d newBufferWithLength:(size_t)W * H * 4 options:0];
        for (unsigned j = 0; j < H; j++) for (unsigned i = 0; i < W; i++) ((uint32_t *)((char *)in.contents + j * row))[i] = before(i, j);
        IOSurfaceRef surface = NULL; id<MTLTexture> t;
        if (k < 3) t = [d newTextureWithDescriptor:x];
        else { surface = IOSurfaceCreate((__bridge CFDictionaryRef)@{ (id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(H), (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfaceBytesPerRow: @(row), (id)kIOSurfacePixelFormat: @((unsigned)'l10r') });
               IOSurfaceLock(surface, 0, NULL); memcpy(IOSurfaceGetBaseAddress(surface), in.contents, row * H); IOSurfaceUnlock(surface, 0, NULL); t = [d newTextureWithDescriptor:x iosurface:surface plane:0]; }
        if (!t) { printf("FAIL %s %ux%u: no texture\n", kinds[k], W, H); failed++; if (surface) CFRelease(surface); continue; }
        if (k == 0 || k == 1) [t replaceRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0 withBytes:in.contents bytesPerRow:row];
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> b;
        if (k == 2) { b = [c blitCommandEncoder]; [b copyFromBuffer:in sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:row * H sourceSize:MTLSizeMake(W, H, 1) toTexture:t destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)]; [b endEncoding]; }
        id<MTLComputeCommandEncoder> z = [c computeCommandEncoder]; [z setComputePipelineState:w]; [z setTexture:t atIndex:0]; [z dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)]; [z endEncoding];
        z = [c computeCommandEncoder]; [z setComputePipelineState:r]; [z setTexture:t atIndex:0]; [z setBuffer:seen offset:0 atIndex:0]; [z dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)]; [z endEncoding];
        b = [c blitCommandEncoder]; [b copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1) toBuffer:out destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row * H];
        if (k == 1) [b synchronizeResource:t]; [b endEncoding]; [c commit]; [c waitUntilCompleted];
        NSMutableData *cpu = [NSMutableData dataWithLength:row * H];
        if (k < 2) [t getBytes:cpu.mutableBytes bytesPerRow:row fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
        if (surface) { IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL); memcpy(cpu.mutableBytes, IOSurfaceGetBaseAddress(surface), row * H); IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL); }
        size_t bad[3] = { 0 }; uint32_t got = 0, want = 0;
        for (unsigned j = 0; j < H; j++) for (unsigned i = 0; i < W; i++) {
            const uint32_t v = i & 1 ? before(i, j) : written(i, j), h[3] = { ((uint32_t *)((char *)out.contents + j * row))[i], ((uint32_t *)seen.contents)[(size_t)j * W + i], k == 2 ? v : ((uint32_t *)((char *)cpu.bytes + j * row))[i] };
            for (int m = 0; m < 3; m++) if (h[m] != v && !bad[m]++) { got = h[m]; want = v; } }
        if (bad[0] || bad[1] || bad[2] || c.error) { failed++; printf("FAIL %s %ux%u: wrong pixels %zu copied, %zu read by a kernel, %zu read by the CPU (%08x for %08x) %s\n", kinds[k], W, H, bad[0], bad[1], bad[2], got, want, c.error.description.UTF8String ?: ""); }
        if (surface) CFRelease(surface);
    } }
    printf("%d of %d passed\n", total - failed, total); return failed != 0;
} }
