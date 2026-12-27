// Buffers whose structure mixes vectors of two sizes, reached through a pointer kept in an object, as Blender's shaders do.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_object_pointers.m -o /tmp/c && /tmp/c
// NM_TEST_PLUGIN=<NVMTLDriver binary> tests a build that is not installed.
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
static id<MTLDevice> card(void) {
    const char *p = getenv("NM_TEST_PLUGIN"); if (!p) return MTLCreateSystemDefaultDevice();
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); exit(3); }
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVAccel"));
    return ((id (*)(id, SEL, mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc], NSSelectorFromString(@"initWithAcceleratorPort:"), s);
}
#define PIXELS 8
#define WORDS 64
// S is the memory the structure is in; the method is kept out of line, so the pointer comes from the object.
static NSString *const HEAD = @"#include <metal_stdlib>\nusing namespace metal;\nconstant int BASE [[function_constant(0)]];\n"
"struct Colors { T4 a, b, c, d; };\nstruct U { Colors colors; T size[4]; T2 p; T2 q; T3 v; };\n"
"class Impl { public: S U *u; uint i; T4 r;\n__attribute__((noinline)) void main() {\n";
static NSString *const TAIL = @"\n} };\nvertex float4 v(uint i [[vertex_id]]) { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1); }\n"
"fragment float4 f(float4 at [[position]], S U *u [[buffer(BASE)]]) { Impl m; m.u = u; m.i = uint(at.x); m.r = T4(0); m.main(); return float4(m.r); }\n";
int main(void) { @autoreleasepool {
    id<MTLDevice> d = card(); if (!d) { puts("no device"); return 2; }
    id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0;
    // The body, and lane l of pixel i as a block. Word n of the buffer holds n + 1.
    typedef float (^want_t)(int i, int l);
    const float (^w)(int) = ^float(int n) { return n + 1; };
    want_t blender = ^float(int i, int l) { return i == 0 ? 0 : (i == 1 ? w(12 + l) : i == 3 ? w(8 + l) : w(l)) * (l < 2 ? w(22 + l) : 1); };
    want_t size = ^float(int i, int l) { return w(4 + l) * w(16 + (i & 3)) + (l < 2 ? w(20 + l) : 0); };
    want_t three = ^float(int i, int l) { return l < 3 ? w(24 + l) + w(l) : w(22 + (i & 1)); };
    want_t second = ^float(int i, int l) { return w(28 * (i & 1) + 4 + l) + (l < 2 ? w(28 * (i & 1) + 20 + l) : 0); };
    want_t put = ^float(int i, int l) { return i ? 0 : (l < 2 ? w(20 + l) : w(l)) + 0; };
    NSArray *tests = @[
        @[@"one of three colours, and a float2", @"constant", @"T2 s = u->q; if (i == 0) r = T4(0); else switch (i) { case 1: r = u->colors.d; break; case 3: r = u->colors.c; break; default: r = u->colors.a; } r.xy *= s;", blender],
        @[@"an element and a float2", @"constant", @"r = u->colors.b * u->size[i & 3]; r.xy += u->p;", size],
        @[@"a float3", @"constant", @"T2 s = u->q; r = T4(u->v + u->colors.a.xyz, s[i & 1]);", three],
        @[@"the second structure", @"constant", @"S U &e = u[i & 1]; T2 s = e.p; r = e.colors.b; r.xy += s;", second],
        @[@"device memory", @"device", @"T2 s = u->q; if (i == 0) r = T4(0); else switch (i) { case 1: r = u->colors.d; break; case 3: r = u->colors.c; break; default: r = u->colors.a; } r.xy *= s;", blender],
        @[@"a method of a method", @"constant", @"inner(); }\n__attribute__((noinline)) void inner() { S U &e = u[i & 1]; T2 s = e.p; r = e.colors.b; r.xy += s; if (i > 9) r.x += u[i & 1].size[i & 3];", second],
        @[@"a store", @"device", @"if (i == 0) { T2 s = u->p; T4 x = u->colors.a; x.xy = s; u->colors.c = x; u->q = s; r = x; }", put],
    ];
    NSArray *types = @[@"float", @"half", @"int"];
    for (NSArray *t in tests) for (NSString *type in types) @autoreleasepool {
        NSError *e = nil; const char *name = [t[0] UTF8String], *tn = type.UTF8String; want_t want = t[3];
        NSString *src = [NSString stringWithFormat:@"%@%@%@", HEAD, t[2], TAIL];
        src = [NSString stringWithFormat:@"#define S %@\n#define T %@\n#define T2 %@2\n#define T3 %@3\n#define T4 %@4\n%@", t[1], type, type, type, type, src];
        id<MTLLibrary> l = [d newLibraryWithSource:src options:nil error:&e];
        if (!l) { printf("FAIL %s, %s: source: %s\n", name, tn, e.localizedDescription.UTF8String); failed++; continue; }
        MTLFunctionConstantValues *k = [MTLFunctionConstantValues new]; int base = 1; [k setConstantValue:&base type:MTLDataTypeInt atIndex:0];
        id<MTLFunction> f = [l newFunctionWithName:@"f" constantValues:k error:&e];
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new]; pd.vertexFunction = [l newFunctionWithName:@"v"]; pd.fragmentFunction = f; pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        id<MTLRenderPipelineState> p = f ? [d newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
        if (!p) { printf("FAIL %s, %s: refused: %.150s\n", name, tn, e.localizedDescription.UTF8String); failed++; continue; }
        id<MTLBuffer> in = [d newBufferWithLength:WORDS * 4 options:MTLResourceStorageModeShared], out = [d newBufferWithLength:PIXELS * 16 options:MTLResourceStorageModeShared];
        for (int n = 0; n < WORDS; n++) {
            if ([type isEqual:@"half"]) ((_Float16 *)in.contents)[n] = n + 1; else if ([type isEqual:@"int"]) ((int *)in.contents)[n] = n + 1; else ((float *)in.contents)[n] = n + 1;
        }
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:PIXELS height:1 mipmapped:NO]; td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> t2 = [d newTextureWithDescriptor:td]; MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor]; rp.colorAttachments[0].texture = t2; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLCommandBuffer> b = [q commandBuffer]; id<MTLRenderCommandEncoder> c = [b renderCommandEncoderWithDescriptor:rp];
        [c setRenderPipelineState:p]; [c setFragmentBuffer:in offset:0 atIndex:1]; [c drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [c endEncoding];
        id<MTLBlitCommandEncoder> bl = [b blitCommandEncoder]; [bl copyFromTexture:t2 sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(PIXELS, 1, 1) toBuffer:out destinationOffset:0 destinationBytesPerRow:PIXELS * 16 destinationBytesPerImage:PIXELS * 16]; [bl endEncoding]; [b commit]; [b waitUntilCompleted];
        if (b.error) { printf("FAIL %s, %s: %s\n", name, tn, b.error.localizedDescription.UTF8String); return 1; }
        int bad = 0; const float *g = out.contents;
        for (int i = 0; i < PIXELS && !bad; i++) for (int n = 0; n < 4 && !bad; n++) if (g[4 * i + n] != want(i, n)) { printf("FAIL %s, %s: pixel %d lane %d is %g, not %g\n", name, tn, i, n, g[4 * i + n], want(i, n)); bad = 1; }
        failed += bad; if (!bad) printf("ok   %s, %s\n", name, tn);
    }
    printf("%d failed\n", failed); return failed != 0;
} }
