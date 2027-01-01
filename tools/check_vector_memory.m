// The loads and stores of plugin/nvmtl_vector_memory.h on the card, against the processor. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_vector_memory.m -o /tmp/v && /tmp/v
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
static double half_value(uint16_t h) { const int e = h >> 10 & 31, m = h & 1023; const double v = e == 31 ? (m ? NAN : INFINITY) : e ? ldexp(1024 + m, e - 25) : ldexp(m, -24); return h & 0x8000 ? -v : v; }
// The half `f` rounds to, by search: 0 to nearest and even, 1 toward 0, 2 up, 3 down.
static uint16_t to_half(float f, int mode) {
    const double a = fabs((double)f); const uint16_t s = signbit(f) ? 0x8000 : 0; if (isnan(f)) return 0x7e00; if (isinf(f)) return s | 0x7c00;
    int lo = 0, hi = 0x7c00; while (hi - lo > 1) { const int m = (lo + hi) / 2; if (half_value(m) <= a) lo = m; else hi = m; }
    const double low = half_value(lo), high = hi == 0x7c00 ? 65536 : half_value(hi); int r = lo;
    if (low != a && (mode == 2 ? !s : mode == 3 ? s != 0 : mode == 0 && (a - low > high - a || (a - low == high - a && lo & 1)))) r = hi;
    return s | r;
}
static int failed, checks;
enum { N = 4096 };
static void run(id<MTLDevice> d, const char *what, NSString *body, id<MTLBuffer> in, int size, void (^want)(uint8_t *)) {
    NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal; kernel void k(device const float*a[[buffer(0)]],device uchar*o[[buffer(1)]],constant uint&one[[buffer(2)]],uint n[[thread_position_in_grid]]){ulong i=n;%@}", body];
    NSError *e = nil; MTLCompileOptions *opt = [MTLCompileOptions new]; opt.fastMathEnabled = NO; checks++;
    id<MTLFunction> f = [[d newLibraryWithSource:s options:opt error:&e] newFunctionWithName:@"k"]; id<MTLComputePipelineState> p = f ? [d newComputePipelineStateWithFunction:f error:&e] : nil;
    if (!p) { failed++; printf("FAIL %s: %.120s\n", what, e.localizedDescription.UTF8String); return; }
    const size_t len = N * 16; id<MTLBuffer> b = [d newBufferWithLength:len options:0]; memset(b.contents, 0x5a, len); uint8_t *w = malloc(len); memset(w, 0x5a, len); want(w);
    id<MTLCommandBuffer> cb = [[d newCommandQueue] commandBuffer]; id<MTLComputeCommandEncoder> x = [cb computeCommandEncoder]; uint32_t one = 1;
    [x setComputePipelineState:p]; [x setBuffer:in offset:0 atIndex:0]; [x setBuffer:b offset:0 atIndex:1]; [x setBytes:&one length:4 atIndex:2];
    [x dispatchThreads:MTLSizeMake(N / 4, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [x endEncoding]; [cb commit]; [cb waitUntilCompleted];
    if (cb.error) { failed++; printf("FAIL %s: GPU error\n", what); free(w); return; }
    int bad = 0; const uint8_t *g = b.contents;
    for (size_t i = 0; i + size <= len; i += size) {
        if (!memcmp(g + i, w + i, size)) continue;
        if (size == 2) { const double x1 = half_value(*(uint16_t *)(g + i)), x2 = half_value(*(uint16_t *)(w + i)); if (isnan(x1) && isnan(x2)) continue; }
        if (size == 4 && isnan(*(float *)(g + i)) && isnan(*(float *)(w + i))) continue;
        if (bad++ < 3) printf("     %s, value %zu: got %x want %x\n", what, i / size, size == 2 ? *(uint16_t *)(g + i) : *(uint32_t *)(g + i), size == 2 ? *(uint16_t *)(w + i) : *(uint32_t *)(w + i));
    }
    if (bad) { failed++; printf("FAIL %s: %d values\n", what, bad); }
    free(w);
}
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLBuffer> in = [d newBufferWithLength:N * 8 options:0]; float *a = in.contents; const uint16_t *h = in.contents; srandom(7);
    // floats around what a half can hold: exact ones, halfway ones, one step beside them, denormal halves and the ends of the range
    static const float ENDS[] = { 0, -0.f, 65504, 65519, 65519.996f, 65520, 65536, -65535, -1e9f, 1e30f, INFINITY, -INFINITY, NAN, 0x1p-24f, 0x1p-25f, 0x1.8p-25f, -0x1p-26f, 1e-30f, -1e-30f, 0x1p-14f, 0x1.ffep-15f, 0x1.fffp-15f };
    for (int i = 0; i < N * 2; i++) {
        const int b = random() & 0x7bff; const double v = half_value(b), u = half_value(b + 1); float f = random() % 3 ? (float)((v + (b == 0x7bff ? 65536 : u)) / 2) : (float)v;
        const int step = random() % 4; if (step == 1) f = nextafterf(f, 1e9f); else if (step == 2) f = nextafterf(f, 0); else if (step == 3) f = (float)(v + (u - v) * (random() % 1000) / 1000.0);
        a[i] = i < 22 ? ENDS[i] : random() & 1 ? -f : f;
    }
    NSString *const T[] = { @"float", @"float2", @"float3", @"float4" }; static const char *const ROUND[] = { "rte", "rtz", "rtp", "rtn" }; enum { M = N / 4 };
    for (int l = 1; l <= 4; l++) for (int al = 0; al < 2; al++) {
        const int step = al && l == 3 ? 4 : l; char name[64];
        for (int m = 0; m < 4; m++) {
            snprintf(name, sizeof name, "vstore%s_half%d_%s", al ? "a" : "", l, ROUND[m]);
            run(d, name, [NSString stringWithFormat:@"%@ v; for(int c=0;c<%d;c++)((thread float*)&v)[c]=a[i*%d+c]; __metal_vstore%s_half(v,i+1,(device half*)o,%d);", T[l - 1], l, l, al ? "a" : "", m], in, 2, ^(uint8_t *w) {
                for (int i = 0; i < M; i++) for (int c = 0; c < l; c++) ((uint16_t *)w)[(i + 1) * step + c] = to_half(a[i * l + c], m); });
        }
        snprintf(name, sizeof name, "vload%s_half%d", al ? "a" : "", l);
        run(d, name, [NSString stringWithFormat:@"%@ v=__metal_vload%s_half(i+one,(device const half*)a,%@()); for(int c=0;c<%d;c++)((device float*)o)[i*4+c]=((thread float*)&v)[c];", T[l - 1], al ? "a" : "", T[l - 1], l], in, 4, ^(uint8_t *w) {
            for (int i = 0; i < M; i++) for (int c = 0; c < l; c++) ((float *)w)[i * 4 + c] = (float)half_value(h[(i + 1) * step + c]); });
    }
    static const struct { const char *t; int size; } E[] = { { "uchar", 1 }, { "short", 2 }, { "half", 2 }, { "int", 4 }, { "float", 4 } };
    for (int k = 0; k < 5; k++) for (int l = 2; l <= 4; l++) {   // from one offset to another, neither a multiple of the vector
        const int z = E[k].size; char name[64]; snprintf(name, sizeof name, "vload and vstore %s%d", E[k].t, l);
        run(d, name, [NSString stringWithFormat:@"%s%d v=__metal_vload(i,(device const %s*)a+1,%s%d()); __metal_vstore(v,i+one,(device %s*)o+1);", E[k].t, l, E[k].t, E[k].t, l, E[k].t], in, z > 1 ? z : 2, ^(uint8_t *w) {
            for (int i = 0; i < M && ((i + 1) * l + l + 1) * z <= N * 16; i++) memcpy(w + ((i + 1) * l + 1) * z, (const uint8_t *)a + (i * l + 1) * z, l * z); });
    }
    run(d, "in threadgroup and thread memory", @"half l[8]; for(int c=0;c<8;c++)l[c]=half(c+1); thread half*p=l; float2 v=__metal_vload_half(i&3,p,float2()); __metal_vstore_half(v.yx,(i+1)&3,p,0); ((device half4*)o)[i]=half4(l[0],l[2],l[4],l[7]);", in, 2, ^(uint8_t *w) {
        for (int i = 0; i < M; i++) { float l[8]; for (int c = 0; c < 8; c++) l[c] = c + 1; const int s = (i & 3) * 2, t = ((i + 1) & 3) * 2; const float x = l[s], y = l[s + 1]; l[t] = y; l[t + 1] = x;
            static const int at[] = { 0, 2, 4, 7 }; for (int c = 0; c < 4; c++) ((uint16_t *)w)[i * 4 + c] = to_half(l[at[c]], 0); } });
    printf("%d checks, %d failed\n", checks, failed); return failed != 0;
} }
