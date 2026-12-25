// Mip levels: generateMipmaps fills every slice, a view makes only its own, and copies into a depth texture leave the rest alone.
// Needs the driver and a card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_mip_levels.m -o /tmp/c && /tmp/c
// NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one. With release 3.4.1 the depth part loses the
// GPU of this process.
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
enum { STEP = 8192, S = 8, L = 4 };
static const struct { const char *name; int type, slices, length, depth; } kind[] = { { "2D", 2, 1, 1, 1 }, { "2D array", 3, 3, 3, 1 }, { "cube", 5, 6, 1, 1 }, { "cube array", 6, 12, 2, 1 }, { "3D", 7, 1, 1, 8 } };
static const struct { const char *name; MTLPixelFormat f; int bytes; } format[] = { { "R32Float", MTLPixelFormatR32Float, 4 }, { "RGBA8Unorm", MTLPixelFormatRGBA8Unorm, 4 }, { "R16Float", MTLPixelFormatR16Float, 2 }, { "R32Uint", MTLPixelFormatR32Uint, 4 }, { "Depth32Float", MTLPixelFormatDepth32Float, 4 } };
static void put(int f, void *p, int i, int v) { if (f == 0) ((float *)p)[i] = v; else if (f == 1) ((uint32_t *)p)[i] = v * 0x01010101u; else if (f == 2) ((_Float16 *)p)[i] = v; else if (f == 3) ((uint32_t *)p)[i] = v; else ((float *)p)[i] = v / 256.f; }
static int get(int f, const void *p, int i) { return f == 0 ? ((const float *)p)[i] : f == 1 ? ((const uint32_t *)p)[i] & 255 : f == 2 ? ((const _Float16 *)p)[i] : f == 3 ? ((const uint32_t *)p)[i] : ((const float *)p)[i] * 256; }
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0;
    // what: 0 copy every level, smallest first; 1 copy level 0 last and generate; 2 generate through a view of levels 1.. of the last slice
    for (int f = 0; f < 5; f++) for (int k = 0; k < 5; k++) for (int what = 0; what < 3; what++) { @autoreleasepool {
        if ((f > 2 && what) || (f == 4 && kind[k].type == 7) || (what == 2 && kind[k].type != 3)) continue;   // Metal generates filterable colour formats only
        MTLTextureDescriptor *x = [MTLTextureDescriptor new]; x.textureType = kind[k].type; x.pixelFormat = format[f].f; x.width = x.height = S; x.depth = kind[k].depth; x.arrayLength = kind[k].length;
        x.mipmapLevelCount = L; x.storageMode = MTLStorageModePrivate; x.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView; id<MTLTexture> t = [d newTextureWithDescriptor:x];
        const int slices = kind[k].slices, bytes = format[f].bytes; id<MTLBuffer> in = [d newBufferWithLength:slices * L * STEP options:0], out = [d newBufferWithLength:slices * L * STEP options:0];
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> b = [c blitCommandEncoder]; total++;
        for (int s = 0; s < slices; s++) for (int l = what ? L - 1 : 0; what ? l >= 0 : l < L; l += what ? -1 : 1) {
            const int w = S >> l, z = MAX(kind[k].depth >> l, 1), at = (s * L + l) * STEP; for (int i = 0; i < w * w * z; i++) put(f, (char *)in.contents + at, i, (s + 1) * 8 + l * 3);
            [b copyFromBuffer:in sourceOffset:at sourceBytesPerRow:w * bytes sourceBytesPerImage:w * w * bytes sourceSize:MTLSizeMake(w, w, z) toTexture:t destinationSlice:s destinationLevel:l destinationOrigin:MTLOriginMake(0, 0, 0)];
        }
        if (what == 1) [b generateMipmapsForTexture:t];
        if (what == 2) [b generateMipmapsForTexture:[t newTextureViewWithPixelFormat:format[f].f textureType:MTLTextureType2D levels:NSMakeRange(1, L - 1) slices:NSMakeRange(slices - 1, 1)]];
        [b endEncoding]; [c commit]; [c waitUntilCompleted]; int bad = c.error != nil; if (bad) printf("     %s\n", c.error.localizedDescription.UTF8String);
        c = [q commandBuffer]; b = [c blitCommandEncoder];
        for (int s = 0; s < slices; s++) for (int l = 0; l < L; l++) { const int w = S >> l, z = MAX(kind[k].depth >> l, 1); [b copyFromTexture:t sourceSlice:s sourceLevel:l sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, w, z) toBuffer:out destinationOffset:(s * L + l) * STEP destinationBytesPerRow:w * bytes destinationBytesPerImage:w * w * bytes]; }
        [b endEncoding]; [c commit]; [c waitUntilCompleted]; bad |= c.error != nil;
        for (int s = 0; s < slices && !bad; s++) for (int l = 0; l < L && !bad; l++) for (int i = 0; i < (S >> l) * (S >> l) * MAX(kind[k].depth >> l, 1); i++) {
            const int from = what == 1 ? 0 : what == 2 && s == slices - 1 && l ? 1 : l, want = (s + 1) * 8 + from * 3, got = get(f, (char *)out.contents + (s * L + l) * STEP, i);
            if (got != want) { bad = 1; printf("     slice %d level %d: got %d want %d\n", s, l, got, want); break; }
        }
        if (bad) { failed++; printf("FAIL %s %s: %s\n", kind[k].name, format[f].name, what == 0 ? "copies" : what == 1 ? "generate" : "generate through a view"); }
        if (c.error) return 1;   // the GPU is gone for this process
    } }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
