// array<sampler, N> with an index known only on the card: every thread must get the sampler it asked for. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_sampler_arrays.m -o /tmp/s && /tmp/s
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
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0; NSError *e = nil; enum { N = 96 };
    // A 4x1 texture 10, 20, 30, 40 sampled at u = 1.3: every address and filter mode gives another number
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:4 height:1 mipmapped:NO]; td.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> t = [d newTextureWithDescriptor:td]; const float px[4] = { 10, 20, 30, 40 }; [t replaceRegion:MTLRegionMake2D(0, 0, 4, 1) mipmapLevel:0 withBytes:px bytesPerRow:16];
    static const struct { MTLSamplerAddressMode a; MTLSamplerMinMagFilter f; float want; } mode[] = { { MTLSamplerAddressModeClampToEdge, 0, 40 }, { MTLSamplerAddressModeRepeat, 0, 20 },
        { MTLSamplerAddressModeMirrorRepeat, 0, 30 }, { MTLSamplerAddressModeClampToZero, 0, 0 }, { MTLSamplerAddressModeRepeat, 1, 17 }, { MTLSamplerAddressModeMirrorRepeat, 1, 33 } };
    id<MTLSamplerState> s[6];
    for (int k = 0; k < 6; k++) { MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new]; sd.sAddressMode = sd.tAddressMode = mode[k].a; sd.minFilter = sd.magFilter = mode[k].f; s[k] = [d newSamplerStateWithDescriptor:sd]; }
    static const struct { int n; const char *index, *extra; } shape[] = { { 2, "i%2", "" }, { 4, "i%4", "" }, { 6, "i%6", "" }, { 16, "i%16", "" }, { 4, "(i*7+1)%4", "+t.sample(q[(i+1)%4],float2(1.3,.5),level(0))*100" } };
    for (int k = 0; k < 6; k++) for (int first = 0; first < 2; first++) {
        if (k == 5 && first) continue;
        const int fragment = k == 5, n = fragment ? 4 : shape[k].n; const char *index = fragment ? "i%4" : shape[k].index, *extra = fragment ? "" : shape[k].extra; total++;
        if (n + first > 16) { total--; continue; }
        NSString *src = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;\n#define V t.sample(q[%s],float2(1.3,.5),level(0))%s\n%s", index, extra, fragment ?
            "vertex float4 v(uint i[[vertex_id]]){return float4(float2(i&1,i>>1)*4-1,0,1);}fragment float4 k(float4 p[[position]],texture2d<float>t[[texture(0)]],array<sampler,4>q[[sampler(0)]]){uint i=uint(p.x);return V;}" :
            [NSString stringWithFormat:@"kernel void k(device float*o[[buffer(0)]],texture2d<float>t[[texture(0)]],array<sampler,%d>q[[sampler(%d)]],uint i[[thread_position_in_grid]]){o[i]=(V).x;}", n, first].UTF8String];
        id<MTLLibrary> l = [d newLibraryWithSource:src options:nil error:&e]; id<MTLBuffer> b = [d newBufferWithLength:N * 16 options:0]; float *r = b.contents; id<MTLCommandBuffer> c = [q commandBuffer];
        char what[64]; snprintf(what, sizeof what, "%s %d samplers from %d [%s]", fragment ? "fragment" : "kernel", n, first, index);
        if (fragment) {
            MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new]; rd.vertexFunction = [l newFunctionWithName:@"v"]; rd.fragmentFunction = [l newFunctionWithName:@"k"]; rd.colorAttachments[0].pixelFormat = MTLPixelFormatR32Float;
            id<MTLRenderPipelineState> p = [d newRenderPipelineStateWithDescriptor:rd error:&e]; if (!p) { failed++; printf("FAIL %s: %.140s\n", what, e.localizedDescription.UTF8String); continue; }
            MTLTextureDescriptor *od = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:N height:1 mipmapped:NO]; od.usage = MTLTextureUsageRenderTarget; od.storageMode = MTLStorageModePrivate; id<MTLTexture> o = [d newTextureWithDescriptor:od];
            MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor new]; pd.colorAttachments[0].texture = o; pd.colorAttachments[0].loadAction = MTLLoadActionClear; pd.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> x = [c renderCommandEncoderWithDescriptor:pd]; [x setRenderPipelineState:p]; [x setFragmentTexture:t atIndex:0]; [x setFragmentSamplerStates:s withRange:NSMakeRange(0, 4)]; [x drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [x endEncoding];
            id<MTLBlitCommandEncoder> y = [c blitCommandEncoder]; [y copyFromTexture:o sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(N, 1, 1) toBuffer:b destinationOffset:0 destinationBytesPerRow:N * 4 destinationBytesPerImage:N * 4]; [y endEncoding];
        } else {
            id<MTLFunction> f = [l newFunctionWithName:@"k"]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil; if (!p) { failed++; printf("FAIL %s: %.140s\n", what, e.localizedDescription.UTF8String); continue; }
            id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; [x setComputePipelineState:p]; [x setBuffer:b offset:0 atIndex:0]; [x setTexture:t atIndex:0]; for (int j = 0; j < n; j++) [x setSamplerState:s[j % 6] atIndex:first + j];
            [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)]; [x endEncoding];
        }
        [c commit]; [c waitUntilCompleted]; int bad = c.error != nil;
        for (int i = 0; i < N && !bad; i++) {
            const float want = k == 4 ? mode[(i * 7 + 1) % 4].want + 100 * mode[(i + 1) % 4].want : mode[i % n % 6].want;
            if (fabsf(r[i] - want) > .2f) { bad = 1; printf("     thread %d got %g want %g\n", i, r[i], want); }
        }
        if (bad) { failed++; printf("FAIL %s\n", what); }
    }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
