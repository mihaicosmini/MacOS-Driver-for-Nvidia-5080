// read() of every texel of a cube, a cube array and their depth forms, at three levels. Needs the driver and a card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_cube_reads.m -o /tmp/c && /tmp/c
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
static const struct { const char *type; int array, depth; } kind[] = { { "texturecube<float", 0, 0 }, { "texturecube<half", 0, 0 }, { "texturecube_array<float", 1, 0 }, { "texturecube_array<half", 1, 0 }, { "depthcube<float", 0, 1 }, { "depthcube_array<float", 1, 1 } };
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0;
    for (int k = 0; k < 6; k++) for (int level = 0; level < 3; level++) for (int form = 0; form < 4; form++) { @autoreleasepool {   // form: 1 the level is a variable, 2 access::read, 3 ushort coordinates
        NSError *e = nil; const int n = 8 >> level, cubes = kind[k].array ? 3 : 1, slices = cubes * 6, depth = kind[k].depth; total++;
        MTLTextureDescriptor *x = [MTLTextureDescriptor new]; x.textureType = kind[k].array ? MTLTextureTypeCubeArray : MTLTextureTypeCube; x.pixelFormat = depth ? MTLPixelFormatDepth32Float : MTLPixelFormatR32Float;
        x.width = x.height = 8; x.arrayLength = cubes; x.mipmapLevelCount = 4; x.storageMode = MTLStorageModePrivate; x.usage = MTLTextureUsageShaderRead; id<MTLTexture> t = [d newTextureWithDescriptor:x];
        id<MTLBuffer> in = [d newBufferWithLength:slices * 4096 options:0], out = [d newBufferWithLength:slices * 256 options:0]; id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
        for (int s = 0; s < slices; s++) for (int l = 3; l >= 0; l--) { const int w = 8 >> l, at = s * 4096 + l * 1024; for (int i = 0; i < w * w; i++) ((float *)((char *)in.contents + at))[i] = (s * 100 + l * 20 + i) / 2048.f;
            [b copyFromBuffer:in sourceOffset:at sourceBytesPerRow:w * 4 sourceBytesPerImage:w * w * 4 sourceSize:MTLSizeMake(w, w, 1) toTexture:t destinationSlice:s destinationLevel:l destinationOrigin:MTLOriginMake(0, 0, 0)]; }
        [b endEncoding];
        NSString *lod = form == 1 ? @",L" : level ? [NSString stringWithFormat:@",%d", level] : @"", *co = form == 3 ? @"ushort2(g.xy),ushort(g.z%6)" : @"g.xy,g.z%6";
        NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;kernel void f(device float*r[[buffer(0)]],constant uint&L[[buffer(1)]],%s%s> x[[texture(0)]],uint3 g[[thread_position_in_grid]]){r[g.x+(g.y+g.z*%d)*%d]=x.read(%@%s%@)%s;}",
            kind[k].type, form == 2 ? ",access::read" : "", n, n, co, kind[k].array ? ",g.z/6" : "", lod, depth ? "" : ".x"];
        if (form == 3) s = [s stringByReplacingOccurrencesOfString:@",g.z/6" withString:@",ushort(g.z/6)"];
        id<MTLLibrary> lib = [d newLibraryWithSource:s options:nil error:&e]; if (!lib) { puts(e.localizedDescription.UTF8String); return 2; }
        id<MTLComputePipelineState> p = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"f"] error:&e]; int bad = !p;
        if (!p) printf("     refused: %.120s\n", e.localizedDescription.UTF8String);
        else { id<MTLComputeCommandEncoder> z = [c computeCommandEncoder]; const uint32_t L = level; [z setComputePipelineState:p]; [z setBuffer:out offset:0 atIndex:0]; [z setBytes:&L length:4 atIndex:1]; [z setTexture:t atIndex:0]; [z dispatchThreads:MTLSizeMake(n, n, slices) threadsPerThreadgroup:MTLSizeMake(n, n, 1)]; [z endEncoding]; }
        [c commit]; [c waitUntilCompleted]; if (c.error) { puts(c.error.localizedDescription.UTF8String); return 1; }
        for (int i = 0; i < slices * n * n && !bad; i++) { const float want = (i / (n * n) * 100 + level * 20 + i % (n * n)) / 2048.f, got = ((float *)out.contents)[i]; if (got != want) { bad = 1; printf("     slice %d texel %d: got %g want %g\n", i / (n * n), i % (n * n), got, want); } }
        if (bad) { failed++; printf("FAIL %s> level %d%s\n", kind[k].type, level, form == 1 ? " as a variable" : form == 2 ? ", access::read" : form == 3 ? ", ushort coordinates" : ""); }
    } }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
