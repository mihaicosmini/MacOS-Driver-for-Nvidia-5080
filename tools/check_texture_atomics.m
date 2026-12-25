// Atomics on textures: many threads on few pixels, against the known result. Needs the driver and a card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_texture_atomics.m -o /tmp/a && /tmp/a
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
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0; enum { N = 4096, W = 4, L = 2 };
    // Pixel p gets the threads i = p, p + 16, p + 32 ...; `first` is what it starts with
    static const struct { const char *name, *body; int64_t first; } op[] = {
        { "add", "t.atomic_fetch_add(AT,X(i))", 5 }, { "sub", "t.atomic_fetch_sub(AT,X(1))", 9 }, { "max", "t.atomic_fetch_max(AT,X(i))", 7 }, { "min", "t.atomic_fetch_min(AT,X(i+3))", 1000000 },
        { "or", "t.atomic_fetch_or(AT,X(1u<<(i/16%31)))", 0 }, { "and", "t.atomic_fetch_and(AT,X(~(1u<<(i/16%8))))", 0x7fffffff }, { "xor", "t.atomic_fetch_xor(AT,X(i))", 21 },
        { "exchange", "o[i]=uint(t.atomic_exchange(AT,X(i+1)).x)", 0 }, { "compare-exchange", "X e=t.atomic_load(AT);while(!t.atomic_compare_exchange_weak(AT,&e,e+X(2)));o[i]=uint(e.x)", 4 } };
    static const struct { MTLTextureType t; const char *type, *at; } kind[] = { { MTLTextureType2D, "texture2d", "uint2(i%4,i/4%4)" }, { MTLTextureType2DArray, "texture2d_array", "uint2(i%4,i/4%4),1" },
        { MTLTextureType3D, "texture3d", "uint3(i%4,i/4%4,1)" }, { MTLTextureType1D, "texture1d", "i%16" } };
    for (int k = 0; k < 4; k++) for (int sign = 0; sign < 2; sign++) for (size_t j = 0; j < sizeof op / sizeof *op; j++) @autoreleasepool {
        char what[80]; snprintf(what, sizeof what, "%s<%s> %s", kind[k].type, sign ? "int" : "uint", op[j].name); total++;
        const int w = k == 3 ? 16 : W, h = k == 3 ? 1 : W;
        MTLTextureDescriptor *td = [MTLTextureDescriptor new]; td.textureType = kind[k].t; td.pixelFormat = sign ? MTLPixelFormatR32Sint : MTLPixelFormatR32Uint; td.width = w; td.height = h;
        if (k == 1) td.arrayLength = L; if (k == 2) td.depth = L; td.storageMode = MTLStorageModePrivate; td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageShaderAtomic;
        id<MTLTexture> t = [d newTextureWithDescriptor:td]; id<MTLBuffer> b = [d newBufferWithLength:64 * L options:0], o = [d newBufferWithLength:N * 4 options:0]; uint32_t *v = b.contents, *r = o.contents;
        for (int p = 0; p < 16 * L; p++) v[p] = (uint32_t)op[j].first;
        NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;\n#define AT %s\ntypedef %s4 X;\nkernel void k(%s<%s,access::read_write>t[[texture(0)]],device uint*o[[buffer(0)]],uint i[[thread_position_in_grid]]){%s;}",
            kind[k].at, sign ? "int" : "uint", kind[k].type, sign ? "int" : "uint", op[j].body];
        MTLCompileOptions *co = [MTLCompileOptions new]; co.languageVersion = MTLLanguageVersion3_1; NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:s options:co error:&e];
        id<MTLFunction> f = [l newFunctionWithName:@"k" constantValues:[MTLFunctionConstantValues new] error:&e]; id<MTLComputePipelineState> ps = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil;
        if (!ps || !t) { failed++; printf("FAIL %s: %.160s\n", what, e.localizedDescription.UTF8String); continue; }
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> x = [c blitCommandEncoder]; const int depth = k == 2 ? L : 1, slices = k == 1 ? L : 1;
        for (int z = 0; z < slices; z++) [x copyFromBuffer:b sourceOffset:64 * z sourceBytesPerRow:w * 4 sourceBytesPerImage:64 sourceSize:MTLSizeMake(w, h, depth) toTexture:t destinationSlice:z destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
        [x endEncoding]; id<MTLComputeCommandEncoder> n = [c computeCommandEncoder]; [n setComputePipelineState:ps]; [n setTexture:t atIndex:0]; [n setBuffer:o offset:0 atIndex:0];
        [n dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [n endEncoding]; x = [c blitCommandEncoder];
        for (int z = 0; z < slices; z++) [x copyFromTexture:t sourceSlice:z sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, depth) toBuffer:b destinationOffset:64 * z destinationBytesPerRow:w * 4 destinationBytesPerImage:64];
        [x endEncoding]; [c commit]; [c waitUntilCompleted];
        int bad = c.error != nil, layer = k == 1 || k == 2;
        for (int p = 0; p < 16 && !bad; p++) {
            uint32_t w0 = (uint32_t)op[j].first, sum = 0, got = v[16 * layer + p];
            for (int i = p; i < N; i += 16) { const uint32_t u = (uint32_t)i; sum += r[i];
                switch (j) { case 0: w0 += u; break; case 1: w0 -= 1; break; case 2: w0 = MAX(w0, u); break; case 3: w0 = MIN(w0, u + 3); break; case 4: w0 |= 1u << (u / 16 % 31); break;
                    case 5: w0 &= ~(1u << (u / 16 % 8)); break; case 6: w0 ^= u; break; case 7: w0 += u + 1; break; case 8: w0 += 2; break; } }
            bad = j == 7 ? got + sum != w0 : got != w0;   // an exchange hands every value on exactly once
            if (layer && v[p] != (uint32_t)op[j].first) bad = 1;   // the other layer is untouched
            if (bad) printf("     pixel %d got %u want %u\n", p, got, w0);
        }
        if (bad) { failed++; printf("FAIL %s\n", what); }
    }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
