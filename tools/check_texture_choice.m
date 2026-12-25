// A texture chosen between arguments by branches and conditions, in a kernel and in a fragment shader. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_texture_choice.m -o /tmp/c && /tmp/c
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
// Texture k is 1 x (k + 1) and holds k * 10 + 3; the shaders choose texture k for value k
static const char *const choice[] = {
    "switch(k){case 0:x=a;break;case 2:x=c;break;default:x=k==3?e:b;}",
    "if(k==0){x=a;y=y*2;}else x=k==1?b:(k==2?c:e);",
    "if(k<2){x=k==0?a:b;y+=1;}else{x=k==2?c:e;y*=3;}",
    "x=a;for(uint j=0;j<k;j++)x=j==0?b:j==1?c:e;",
    "if(k==0)x=a;else if(k==1)x=b;else x=k==2?c:e;",
    "x=k==0?a:k==1?b:k==2?c:e;",
};
static const char *const use[] = { "x.sample(s,float2(.5)).x*255+.5", "x.read(uint2(0)).x*255+.5", "x.gather(s,float2(.5)).y*255+.5", "x.get_height()*10-7", "x.sample(s,float2(.5)).x*127.5+x.read(uint2(0,k)).x*127.5+.5" };
#define ARGS "texture2d<%s> a[[texture(0)]],texture2d<%s> b[[texture(1)]],texture2d<%s> c[[texture(2)]],texture2d<%s> e[[texture(3)]]"
int main(void) { @autoreleasepool {
    id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; int failed = 0, total = 0; NSError *e = nil; id<MTLTexture> t[4];
    for (int k = 0; k < 4; k++) { MTLTextureDescriptor *x = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:1 height:k + 1 mipmapped:NO]; t[k] = [d newTextureWithDescriptor:x]; uint8_t v[4]; memset(v, k * 10 + 3, 4); [t[k] replaceRegion:MTLRegionMake2D(0, 0, 1, k + 1) mipmapLevel:0 withBytes:v bytesPerRow:1]; }
    for (int m = 0; m < 6; m++) for (int n = 0; n < 5; n++) for (int fragment = 0; fragment < 2; fragment++) { @autoreleasepool {
        const char *type = n & 1 ? "float" : "half"; NSString *args = [NSString stringWithFormat:@ARGS, type, type, type, type];
        NSString *body = [NSString stringWithFormat:@"uint y=k+1;texture2d<%s> x;%s", type, choice[m]];
        NSString *s = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;constexpr sampler s;struct V{float4 p[[position]];};vertex V v(uint i[[vertex_id]]){return{float4(float2(i&1,i>>1)*4-1,0,1)};}"
            "kernel void f(device uint2*r[[buffer(0)]],%@,uint i[[thread_position_in_grid]]){uint k=i&3;%@ r[i]=uint2(%s,y);}fragment uint2 g(V z[[stage_in]],%@){uint k=uint(z.p.x)&3;%@ return uint2(%s,y);}", args, body, use[n], args, body, use[n]];
        id<MTLLibrary> l = [d newLibraryWithSource:s options:nil error:&e]; total++; if (!l) { puts(e.localizedDescription.UTF8String); return 2; }
        id<MTLBuffer> o = [d newBufferWithLength:256 options:0]; id<MTLCommandBuffer> c = [q commandBuffer]; id p;
        if (!fragment) {
            p = [d newComputePipelineStateWithFunction:[l newFunctionWithName:@"f"] error:&e]; if (!p) goto refused;
            id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; [x setComputePipelineState:p]; [x setBuffer:o offset:0 atIndex:0]; [x setTextures:t withRange:NSMakeRange(0, 4)]; [x dispatchThreads:MTLSizeMake(8, 1, 1) threadsPerThreadgroup:MTLSizeMake(8, 1, 1)]; [x endEncoding];
        } else {
            MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new]; r.vertexFunction = [l newFunctionWithName:@"v"]; r.fragmentFunction = [l newFunctionWithName:@"g"]; r.colorAttachments[0].pixelFormat = MTLPixelFormatRG32Uint;
            p = [d newRenderPipelineStateWithDescriptor:r error:&e]; if (!p) goto refused;
            MTLTextureDescriptor *x = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG32Uint width:8 height:1 mipmapped:NO]; x.usage = MTLTextureUsageRenderTarget; x.storageMode = MTLStorageModePrivate; id<MTLTexture> y = [d newTextureWithDescriptor:x];
            MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor new]; pd.colorAttachments[0].texture = y; pd.colorAttachments[0].loadAction = MTLLoadActionClear; pd.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> z = [c renderCommandEncoderWithDescriptor:pd]; [z setRenderPipelineState:p]; [z setFragmentTextures:t withRange:NSMakeRange(0, 4)]; [z drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [z endEncoding];
            id<MTLBlitCommandEncoder> w = [c blitCommandEncoder]; [w copyFromTexture:y sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(8, 1, 1) toBuffer:o destinationOffset:0 destinationBytesPerRow:256 destinationBytesPerImage:256]; [w endEncoding];
        }
        [c commit]; [c waitUntilCompleted]; const uint32_t *v = o.contents; int bad = c.error != nil;
        for (uint32_t i = 0; i < 8 && !bad; i++) { const uint32_t k = i & 3, y = m == 1 && !k ? 2 : m == 2 ? k < 2 ? k + 2 : (k + 1) * 3 : k + 1; if (v[i * 2] != k * 10 + 3 || v[i * 2 + 1] != y) { bad = 1; printf("     %u got %u, %u want %u, %u\n", i, v[i * 2], v[i * 2 + 1], k * 10 + 3, y); } }
        if (bad) { failed++; printf("FAIL %s: %s, %s\n", fragment ? "fragment" : "kernel", choice[m], use[n]); }
        continue;
refused: failed++; printf("FAIL %s: %s, %s: %.120s\n", fragment ? "fragment" : "kernel", choice[m], use[n], e.localizedDescription.UTF8String);
    } }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
