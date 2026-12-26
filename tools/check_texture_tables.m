// Textures and samplers kept in tables of pointers, as Chromium's WebGL writes them, read on the card.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_texture_tables.m -o /tmp/c && /tmp/c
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
#define N 8
static NSString *const HEAD = @"#include <metal_stdlib>\nusing namespace metal;\n"
"template<typename T> struct Entry { thread T *texture; thread sampler *smp; };\n"
"template<typename T> __attribute__((always_inline)) float4 pick(thread Entry<T> &e, float2 at) { return e.texture->sample(*e.smp, at); }\n"
"struct V { float4 p [[position]]; float2 uv; int page [[flat]]; };\n"
"vertex V v(uint i [[vertex_id]], uint page [[instance_id]]) { float2 q = float2(i & 1, i >> 1); V o; o.uv = float2(1.25, .5); o.page = int(page);\n"
"  o.p = float4((float(page) + q.x) / 4 - 1, q.y * 2 - 1, 0, 1); return o; }\n"
"template<int N> struct Table { array<Entry<texture2d<float>>, N> t; };\n";
// Every entry is filled by a line of its own, as Chromium does.
static NSString *fill(int count) {
    NSMutableString *f = [NSMutableString stringWithFormat:@"Table<%d> e;", count];
    for (int k = 0; k < count; k++) [f appendFormat:@" e.t[%d].texture = &t[%d]; e.t[%d].smp = &s[%d];", k, k, k, k];
    return f;
}
#define ARGS @"V i [[stage_in]], array<texture2d<float>, COUNT> t [[texture(0)]], array<sampler, COUNT> s [[sampler(0)]]"
#define KEEP @"__attribute__((noinline)) "
// Texture k is 1, 2 and 3 plus 10 k from left to right; sampler k clamps when k is even and repeats when it is odd, so
// x = 1.25 reads the last column of an even one and the first of an odd one.
static float texel(int k) { return 10 * k + (k & 1 ? 1 : 3); }
int main(void) { @autoreleasepool {
    id<MTLDevice> d = card(); if (!d) { puts("no device"); return 2; }
    id<MTLCommandQueue> q = [d newCommandQueue]; NSError *e = nil; int failed = 0;
    NSMutableArray *textures = [NSMutableArray array], *samplers = [NSMutableArray array];
    for (int k = 0; k < N; k++) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:3 height:1 mipmapped:NO];
        id<MTLTexture> t = [d newTextureWithDescriptor:td]; float px[3] = { 10 * k + 1, 10 * k + 2, 10 * k + 3 };
        [t replaceRegion:MTLRegionMake2D(0, 0, 3, 1) mipmapLevel:0 withBytes:px bytesPerRow:12]; [textures addObject:t];
        MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new]; sd.sAddressMode = k & 1 ? MTLSamplerAddressModeRepeat : MTLSamplerAddressModeClampToEdge; [samplers addObject:[d newSamplerStateWithDescriptor:sd]];
    }
    // name, entries, code; what page p must read is worked out below
    NSArray *tests = @[
        @[@"a branch per entry, in a helper", @8, [NSString stringWithFormat:@"%@void h(thread float4 &o, thread V &i, thread Table<8> &e) { o = 0;\n"
            "if (i.page == 0) o = pick(e.t[0], i.uv); else if (i.page == 1) o = pick(e.t[1], i.uv); else if (i.page == 2) o = pick(e.t[2], i.uv); else if (i.page == 3) o = pick(e.t[3], i.uv);\n"
            "else if (i.page == 4) o = pick(e.t[4], i.uv); else if (i.page == 5) o = pick(e.t[5], i.uv); else if (i.page == 6) o = pick(e.t[6], i.uv); else if (i.page == 7) o = pick(e.t[7], i.uv); }\n"
            "fragment float4 f(%@) { FILL float4 o; h(o, i, e); return o; }", KEEP, ARGS]],
        @[@"entries handed on to a second helper", @8, [NSString stringWithFormat:@"%@float4 g(Entry<texture2d<float>> e, float2 at, int n) { float4 r = 0; for (int k = 0; k < n; k++) r += pick(e, at) / float(n); return r; }\n"
            "%@void h(thread float4 &o, thread V &i, thread Table<8> &e) { o = 0; if (i.page < 4) o = g(e.t[2], i.uv, i.page + 1); else o = g(e.t[7], i.uv, 2); }\n"
            "fragment float4 f(%@) { FILL float4 o; h(o, i, e); return o; }", KEEP, KEEP, ARGS]],
        @[@"an array of one", @1, [NSString stringWithFormat:@"fragment float4 f(%@) { return t[0].sample(s[0], i.uv); }", ARGS]],
        @[@"a table of one, in a helper", @1, [NSString stringWithFormat:@"%@float4 h(thread V &i, thread Table<1> &e) { float4 r = 0; for (int k = 0; k <= i.page; k++) r += pick(e.t[0], i.uv); return r / float(i.page + 1); }\n"
            "fragment float4 f(%@) { FILL return h(i, e); }", KEEP, ARGS]],
        @[@"an index known on the card", @8, [NSString stringWithFormat:@"fragment float4 f(%@) { FILL return pick(e.t[i.page], i.uv); }", ARGS]],
        @[@"an index known on the card, in a helper", @8, [NSString stringWithFormat:@"%@float4 h(thread V &i, thread Table<8> &e) { float4 r = 0; for (int k = 0; k < 8; k++) if (k == i.page) r += pick(e.t[k], i.uv); return r; }\n"
            "fragment float4 f(%@) { FILL return h(i, e); }", KEEP, ARGS]],
        @[@"the size at an index", @8, [NSString stringWithFormat:@"fragment float4 f(%@) { FILL return float(e.t[i.page].texture->get_width()) + float(i.page); }", ARGS]],
    ];
    for (NSUInteger n = 0; n < tests.count; n++) {
        const int count = [tests[n][1] intValue];
        NSString *src = [[HEAD stringByAppendingString:tests[n][2]] stringByReplacingOccurrencesOfString:@"COUNT" withString:[tests[n][1] stringValue]];
        src = [src stringByReplacingOccurrencesOfString:@"FILL" withString:fill(count)];
        id<MTLLibrary> l = [d newLibraryWithSource:src options:nil error:&e]; if (!l) { printf("FAIL %s: %s\n", [tests[n][0] UTF8String], e.localizedDescription.UTF8String); failed++; continue; }
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new]; pd.vertexFunction = [l newFunctionWithName:@"v"]; pd.fragmentFunction = [l newFunctionWithName:@"f"]; pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        id<MTLRenderPipelineState> ps = pd.fragmentFunction ? [d newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
        if (!ps) { printf("FAIL %s: refused: %.160s\n", [tests[n][0] UTF8String], e.localizedDescription.UTF8String); failed++; continue; }
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:N height:1 mipmapped:NO]; td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> target = [d newTextureWithDescriptor:td]; id<MTLBuffer> back = [d newBufferWithLength:N * 16 options:0];
        MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new]; rp.colorAttachments[0].texture = target; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:rp]; [r setRenderPipelineState:ps];
        for (int k = 0; k < count; k++) { [r setFragmentTexture:textures[k] atIndex:k]; [r setFragmentSamplerState:samplers[k] atIndex:k]; }
        [r drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:N]; [r endEncoding];
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder]; [b copyFromTexture:target sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(N, 1, 1) toBuffer:back destinationOffset:0 destinationBytesPerRow:N * 16 destinationBytesPerImage:N * 16]; [b endEncoding];
        [cb commit]; [cb waitUntilCompleted]; if (cb.error) { printf("FAIL %s: %s\n", [tests[n][0] UTF8String], cb.error.localizedDescription.UTF8String); return 1; }
        int wrong = 0; const float *got = back.contents;
        for (int p = 0; p < N; p++) {
            const float want = n == 1 ? texel(p < 4 ? 2 : 7) : n == 6 ? 3 + p : count == 1 ? texel(0) : texel(p);
            if (fabsf(got[p * 4] - want) > 1e-3f * want) { if (!wrong++) printf("     page %d: %g, not %g\n", p, got[p * 4], want); }
        }
        failed += wrong != 0; printf("%s %s\n", wrong ? "FAIL" : "ok  ", [tests[n][0] UTF8String]);
    }
    printf("%d failed\n", failed); return failed != 0;
} }
