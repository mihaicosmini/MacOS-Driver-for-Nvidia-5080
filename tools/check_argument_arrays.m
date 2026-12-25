// Arrays of textures in an argument buffer, filled by an argument encoder and by gpuResourceID. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_argument_arrays.m -o /tmp/a && /tmp/a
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
enum { N = 16, BIG = 100 };
// Texture k is 1 x 1 (layered: two layers, the second 100 more) and holds k + 1
#define V(x) "uint(" x "*255+.5)"
typedef uint32_t (^want)(uint32_t i);
static const struct { const char *what, *fields, *body; int count, kind; want w; } test[] = {
    { "run-time index", "array<texture2d<float>,4> t;", "r[i]=" V("a.t[i&3].read(uint2(0)).x") ";", 4, 0, ^uint32_t(uint32_t i) { return (i & 3) + 1; } },
    { "constant index", "array<texture2d<float>,4> t;", "r[i]=" V("a.t[1].read(uint2(0)).x") "+" V("a.t[3].read(uint2(0)).x") "*10;", 4, 0, ^uint32_t(uint32_t i) { return 42; } },
    { "uniform index", "array<texture2d<float>,4> t;", "r[i]=" V("a.t[k].read(uint2(0)).x") ";", 4, 0, ^uint32_t(uint32_t i) { return 3; } },
    { "index plus one", "array<texture2d<float>,4> t;", "r[i]=" V("a.t[(i&1)+1].sample(s,float2(.5)).x") ";", 4, 0, ^uint32_t(uint32_t i) { return (i & 1) + 2; } },
    { "C array", "texture2d<float> t[4];", "r[i]=" V("a.t[i&3].sample(s,float2(.5)).x") "+" V("a.t[2].read(uint2(0)).x") "*10;", 4, 0, ^uint32_t(uint32_t i) { return (i & 3) + 31; } },
    { "half", "array<texture2d<half>,4> t;", "r[i]=" V("float(a.t[i&3].read(uint2(0)).x)") ";", 4, 0, ^uint32_t(uint32_t i) { return (i & 3) + 1; } },
    { "between other fields", "float x;texture2d<float> q;array<texture2d<float>,3> t;array<texture2d<float>,3> z;constant uint*p;", "r[i]=" V("a.q.read(uint2(0)).x") "+" V("a.t[i%3].read(uint2(0)).x") "*10+" V("a.z[2].read(uint2(0)).x") "*100;", 7, 0, ^uint32_t(uint32_t i) { return 1 + (i % 3 + 2) * 10 + 700; } },
    { "100 textures", "array<texture2d<float>,100> t;", "r[i]=" V("a.t[i*6+3].read(uint2(0)).x") ";", 100, 0, ^uint32_t(uint32_t i) { return i * 6 + 4; } },
    { "100 textures, constant", "array<texture2d<float>,100> t;", "r[i]=" V("a.t[77].read(uint2(0)).x") "+" V("a.t[i].read(uint2(0)).x") "*100;", 100, 0, ^uint32_t(uint32_t i) { return 78 + (i + 1) * 100; } },
    { "loop", "array<texture2d<float>,4> t;", "uint n=0;for(uint j=0;j<=(i&3);j++)n+=" V("a.t[j].read(uint2(0)).x") ";r[i]=n;", 4, 0, ^uint32_t(uint32_t i) { uint32_t j = (i & 3) + 1; return j * (j + 1) / 2; } },
    { "layered", "array<texture2d_array<float>,3> t;", "r[i]=" V("a.t[i%3].read(uint2(0),i&1).x") ";", 3, 1, ^uint32_t(uint32_t i) { return i % 3 + 1 + (i & 1) * 100; } },
    { "depth arrays", "array<depth2d_array<float>,2> t;", "r[i]=" V("a.t[i&1].sample(s,float2(.5),1)") ";", 2, 2, ^uint32_t(uint32_t i) { return (i & 1) + 101; } },
    { "size alone", "texture2d<float> x;texture2d<float> t;", "r[i]=a.x.get_width()+a.t.get_height()*10;", 2, 0, ^uint32_t(uint32_t i) { return 11; } },
    { "size alone, array", "array<texture2d<float>,3> t;", "r[i]=a.t[i%3].get_width();", 3, 0, ^uint32_t(uint32_t i) { return 1; } },
    { "depth read alone", "depth2d_array<float> x;depth2d_array<float> t;", "r[i]=" V("a.t.read(uint2(0),i&1)") ";", 2, 2, ^uint32_t(uint32_t i) { return 2 + (i & 1) * 100; } },
    { "written", "array<texture2d<float,access::write>,2> t;", "if(i==0){a.t[0].write(float4(9/255.),uint2(0));a.t[1].write(float4(8/255.),uint2(0));}r[i]=1;", 2, 3, ^uint32_t(uint32_t i) { return 1; } },
};
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0; NSError *e = nil;
    for (size_t j = 0; j < sizeof test / sizeof *test; j++) for (int encoder = 0; encoder < 2; encoder++) { @autoreleasepool {
        NSMutableArray<id<MTLTexture>> *t = [NSMutableArray array]; const int kind = test[j].kind, layers = kind == 1 || kind == 2 ? 2 : 1;
        for (int k = 0; k < test[j].count; k++) {
            MTLTextureDescriptor *x = [MTLTextureDescriptor new]; x.textureType = layers == 2 ? MTLTextureType2DArray : MTLTextureType2D; x.pixelFormat = kind == 2 ? MTLPixelFormatDepth32Float : MTLPixelFormatR8Unorm; x.width = x.height = 1; x.arrayLength = layers;
            x.usage = kind == 3 ? 3 : 1; x.storageMode = kind == 2 ? MTLStorageModePrivate : MTLStorageModeShared; id<MTLTexture> y = [d newTextureWithDescriptor:x]; [t addObject:y];
            for (int s = 0; s < layers; s++) {
                const uint8_t v = k + 1 + s * 100; const float f = v / 255.f;
                if (kind != 2) { [y replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 slice:s withBytes:&v bytesPerRow:1 bytesPerImage:1]; continue; }
                id<MTLBuffer> b = [d newBufferWithBytes:&f length:4 options:0]; id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> z = [c blitCommandEncoder];
                [z copyFromBuffer:b sourceOffset:0 sourceBytesPerRow:4 sourceBytesPerImage:4 sourceSize:MTLSizeMake(1, 1, 1) toTexture:y destinationSlice:s destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)]; [z endEncoding]; [c commit]; [c waitUntilCompleted];
            }
        }
        NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;constexpr sampler s;struct A{%s};kernel void f(device uint*r[[buffer(0)]],constant A&a[[buffer(1)]],constant uint&k[[buffer(2)]],uint i[[thread_position_in_grid]]){%s}", test[j].fields, test[j].body];
        id<MTLFunction> f = [[d newLibraryWithSource:s options:nil error:&e] newFunctionWithName:@"f"]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil; total++;
        if (!p) { failed++; printf("FAIL %s: %.200s\n", test[j].what, e.localizedDescription.UTF8String); continue; }
        id<MTLArgumentEncoder> a = [f newArgumentEncoderWithBufferIndex:1]; id<MTLBuffer> ab = [d newBufferWithLength:1024 options:0], r = [d newBufferWithLength:N * 4 options:0]; int bad = 0; const int fields = !strcmp(test[j].what, "between other fields");
        const NSUInteger want = fields ? 72 : test[j].count * 8; if (a.encodedLength != want) { bad = 1; printf("     encodedLength %lu, want %lu\n", (unsigned long)a.encodedLength, (unsigned long)want); }
        MTLComputePipelineReflection *info = nil; [d newComputePipelineStateWithFunction:f options:MTLPipelineOptionArgumentInfo | MTLPipelineOptionBufferTypeInfo reflection:&info error:nil];
        for (id<MTLBinding> y in info.bindings) if (y.index == 1 && y.type == MTLBindingTypeBuffer) { NSUInteger n = 0; for (MTLStructMember *z in ((id<MTLBufferBinding>)y).bufferStructType.members) n += [z.name isEqual:@"t"]; if (n != 1) { bad = 1; printf("     %lu members named t\n", (unsigned long)n); } }
        if (encoder) {
            [a setArgumentBuffer:ab offset:0]; id<MTLTexture> __unsafe_unretained all[BIG]; for (NSUInteger k = 0; k < t.count; k++) all[k] = t[k];
            [a setTextures:all withRange:NSMakeRange(fields, t.count)];
        } else for (NSUInteger k = 0; k < t.count; k++) ((uint64_t *)ab.contents)[k + fields] = t[k].gpuResourceID._impl;
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; const uint32_t two = 2; [x setComputePipelineState:p]; [x setBuffer:r offset:0 atIndex:0]; [x setBuffer:ab offset:0 atIndex:1]; [x setBytes:&two length:4 atIndex:2];
        for (id<MTLTexture> y in t) [x useResource:y usage:kind == 3 ? 3 : 1]; [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(N, 1, 1)]; [x endEncoding]; [c commit]; [c waitUntilCompleted];
        const uint32_t *v = r.contents; bad |= c.error != nil;
        for (int i = 0; i < N && !bad; i++) if (v[i] != test[j].w(i)) { bad = 1; printf("     %d got %u want %u\n", i, v[i], test[j].w(i)); }
        if (kind == 3) for (int k = 0; k < 2; k++) { uint8_t y = 0; [t[k] getBytes:&y bytesPerRow:1 fromRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0]; if (y != 9 - k) { bad = 1; printf("     texture %d holds %d\n", k, y); } }
        if (bad) { failed++; printf("FAIL %s%s\n", test[j].what, encoder ? ", argument encoder" : ""); }
    } }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
