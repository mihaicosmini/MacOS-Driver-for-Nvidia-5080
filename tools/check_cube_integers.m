// sample() of every texel of cubes of integers and of the stencil of a cube. Needs the driver and a card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_cube_integers.m -o /tmp/c && /tmp/c
// NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one.
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
static id<MTLDevice> device(void) {
    const char *p = getenv("NM_TEST_PLUGIN"); if (!p) return MTLCreateSystemDefaultDevice();
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); exit(3); }
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    return ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
}
enum { W = 8, CUBES = 3, STRIDE = 1024 };   // a slice's level starts every STRIDE bytes
static const struct { const char *name, *type; MTLPixelFormat format, view; int bytes, lanes, sign; } F[] = {
    { "R32Uint", "uint", MTLPixelFormatR32Uint, 0, 4, 1, 0 }, { "R32Sint", "int", MTLPixelFormatR32Sint, 0, 4, 1, 1 }, { "RGBA32Uint", "uint", MTLPixelFormatRGBA32Uint, 0, 4, 4, 0 },
    { "RGBA8Uint", "uint", MTLPixelFormatRGBA8Uint, 0, 1, 4, 0 }, { "RGBA8Sint", "int", MTLPixelFormatRGBA8Sint, 0, 1, 4, 1 }, { "RG16Uint", "ushort", MTLPixelFormatRG16Uint, 0, 2, 2, 0 },
    { "RG16Sint", "short", MTLPixelFormatRG16Sint, 0, 2, 2, 1 }, { "Stencil8", "uint", MTLPixelFormatStencil8, 0, 1, 1, 0 }, { "stencil of Depth32Float_Stencil8", "uint", MTLPixelFormatDepth32Float_Stencil8, MTLPixelFormatX32_Stencil8, 1, 1, 0 },
};
static const char *const FORM[] = { "sample, sampler in the shader", "sample, sampler as an argument" };
static uint32_t value(const uint8_t *p, int bytes, int sign) { return bytes == 4 ? *(uint32_t *)p : bytes == 2 ? (sign ? (uint32_t)*(int16_t *)p : *(uint16_t *)p) : sign ? (uint32_t)*(int8_t *)p : *p; }
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0; id<MTLSamplerState> ss = [d newSamplerStateWithDescriptor:({ MTLSamplerDescriptor *x = [MTLSamplerDescriptor new]; x.mipFilter = MTLSamplerMipFilterNearest; x; })];
    for (size_t f = 0; f < sizeof F / sizeof *F; f++) for (int array = 0; array < 2; array++) {
        const int slices = (array ? CUBES : 1) * 6, size = F[f].bytes * F[f].lanes; srandom((unsigned)f * 2 + array);
        MTLTextureDescriptor *x = [MTLTextureDescriptor new]; x.textureType = array ? MTLTextureTypeCubeArray : MTLTextureTypeCube; x.pixelFormat = F[f].format; x.width = x.height = W; x.arrayLength = array ? CUBES : 1;
        x.mipmapLevelCount = 3; x.storageMode = MTLStorageModePrivate; x.usage = MTLTextureUsageShaderRead | (F[f].view ? MTLTextureUsagePixelFormatView : 0);
        id<MTLTexture> t = [d newTextureWithDescriptor:x], v = F[f].view ? [t newTextureViewWithPixelFormat:F[f].view] : t; id<MTLBuffer> in = [d newBufferWithLength:slices * 3 * STRIDE options:0];
        for (NSUInteger i = 0; i < in.length; i++) ((uint8_t *)in.contents)[i] = random() % 5 ? random() : random() % 2 ? 0 : 0xff;
        // what a float would spoil: small numbers (denormals), a signalling NaN, -0
        if (F[f].bytes == 4) { static const uint32_t odd[] = { 1, 0x7f800001, 0xffffffff, 0x80000000, 0x007fffff, 0xff800001 }; memcpy(in.contents, odd, sizeof odd); }
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
        for (int s = 0; s < slices; s++) for (int l = 0; l < 3; l++) [b copyFromBuffer:in sourceOffset:(s * 3 + l) * STRIDE sourceBytesPerRow:(W >> l) * size sourceBytesPerImage:(W >> l) * (W >> l) * size sourceSize:MTLSizeMake(W >> l, W >> l, 1) toTexture:t destinationSlice:s destinationLevel:l destinationOrigin:MTLOriginMake(0, 0, 0) options:F[f].view ? MTLBlitOptionStencilFromDepthStencil : 0];
        [b endEncoding]; [c commit]; [c waitUntilCompleted]; if (c.error) { puts(c.error.localizedDescription.UTF8String); return 1; }
        for (int form = 0; form < 2; form++) for (int level = 0; level < 3; level++) { @autoreleasepool {
            NSError *e = nil; const int n = W >> level; total++;
            NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal; constexpr sampler in_shader(mip_filter::nearest);\n"
                "kernel void k(device uint4*o[[buffer(0)]],constant uint&L[[buffer(1)]],texturecube%s<%s> x[[texture(0)]],sampler given[[sampler(0)]],uint3 g[[thread_position_in_grid]]){uint n=%d,f=g.z%%6;"
                "float2 p=(float2(g.xy)*2+1)/n-1;float3 v[6]={{1,-p.y,-p.x},{-1,-p.y,p.x},{p.x,1,p.y},{p.x,-1,-p.y},{p.x,-p.y,1},{-p.x,-p.y,-1}};auto r=%s;o[g.x+(g.y+g.z*n)*n]=uint4(int4(r));}",
                array ? "_array" : "", F[f].type, n, form ? (array ? "x.sample(given,v[f],g.z/6,level(L))" : "x.sample(given,v[f],level(L))") : array ? "x.sample(in_shader,v[f],g.z/6,level(L))" : "x.sample(in_shader,v[f],level(L))"];
            id<MTLLibrary> lib = [d newLibraryWithSource:s options:nil error:&e]; if (!lib) { puts(e.localizedDescription.UTF8String); return 2; }
            id<MTLFunction> k = [lib newFunctionWithName:@"k"]; id<MTLComputePipelineState> p = k ? [d newComputePipelineStateWithFunction:k error:&e] : nil; int bad = !p;
            if (!p) printf("     refused: %.120s\n", e.localizedDescription.UTF8String);
            else {
                id<MTLBuffer> out = [d newBufferWithLength:slices * n * n * 16 options:0]; c = [q commandBuffer]; id<MTLComputeCommandEncoder> z = [c computeCommandEncoder]; const uint32_t L = level;
                [z setComputePipelineState:p]; [z setBuffer:out offset:0 atIndex:0]; [z setBytes:&L length:4 atIndex:1]; [z setTexture:v atIndex:0]; [z setSamplerState:ss atIndex:0]; [z dispatchThreads:MTLSizeMake(n, n, slices) threadsPerThreadgroup:MTLSizeMake(n, n, 1)]; [z endEncoding];
                [c commit]; [c waitUntilCompleted]; if (c.error) { puts(c.error.localizedDescription.UTF8String); return 1; }
                for (int i = 0; i < slices * n * n && !bad; i++) for (int lane = 0; lane < F[f].lanes && !bad; lane++) {
                    const uint32_t want = value((uint8_t *)in.contents + (i / (n * n) * 3 + level) * STRIDE + i % (n * n) * size + lane * F[f].bytes, F[f].bytes, F[f].sign), got = ((uint32_t *)out.contents)[i * 4 + lane];
                    if (got != want) { bad = 1; printf("     slice %d texel %d lane %d: got %x want %x\n", i / (n * n), i % (n * n), lane, got, want); }
                }
            }
            if (bad) { failed++; printf("FAIL cube%s of %s, %s, level %d\n", array ? " array" : "", F[f].name, FORM[form], level); }
        } }
    }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
