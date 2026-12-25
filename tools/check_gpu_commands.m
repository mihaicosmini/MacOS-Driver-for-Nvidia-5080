// A kernel that encodes commands into an indirect command buffer must not cost the process its GPU. Needs the driver.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/check_gpu_commands.m -o /tmp/g && /tmp/g
// NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one. The encoded commands themselves do not run.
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
static int failed, total;
static void check(BOOL good, const char *what) { total++; if (!good) { failed++; printf("FAIL %s\n", what); } }
static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;struct C{command_buffer c;};"
    "kernel void work(device uint*o[[buffer(0)]],uint i[[thread_position_in_grid]]){o[i]=i*3+1;}"
    "kernel void encode(constant C&a[[buffer(0)]],device uint*o[[buffer(1)]],uint i[[thread_position_in_grid]]){compute_command c(a.c,i);c.set_kernel_buffer(o+i*256,0);c.concurrent_dispatch_threadgroups(uint3(1),uint3(32,1,1));}"
    "kernel void draws(constant C&a[[buffer(0)]],constant float4*q[[buffer(1)]],uint i[[thread_position_in_grid]]){render_command c(a.c,i);c.set_vertex_buffer(q+i*2,0);c.draw_primitives(primitive_type::triangle_strip,0,4,1,0);}";
int main(void) { @autoreleasepool {
    enum { N = 8 }; NSError *e = nil; id<MTLDevice> d = device(); id<MTLCommandQueue> q = [d newCommandQueue]; id<MTLLibrary> l = [d newLibraryWithSource:source options:nil error:&e]; if (!l) { puts(e.description.UTF8String); return 2; }
    id<MTLComputePipelineState> work = [d newComputePipelineStateWithFunction:[l newFunctionWithName:@"work"] error:&e]; id<MTLBuffer> o = [d newBufferWithLength:N * 1024 options:0]; uint32_t *r = o.contents;
    for (NSString *name in @[@"encode", @"draws"]) for (int copy = 0; copy < 2; copy++) {
        const BOOL compute = [name isEqual:@"encode"]; id<MTLFunction> f = [l newFunctionWithName:name]; id<MTLComputePipelineState> p = [d newComputePipelineStateWithFunction:f error:&e]; if (!p) { puts(e.description.UTF8String); return 2; }
        MTLIndirectCommandBufferDescriptor *cd = [MTLIndirectCommandBufferDescriptor new]; cd.commandTypes = compute ? MTLIndirectCommandTypeConcurrentDispatch : MTLIndirectCommandTypeDraw; cd.inheritPipelineState = YES; cd.inheritBuffers = NO; if (compute) cd.maxKernelBufferBindCount = 1; else cd.maxVertexBufferBindCount = 1;
        id<MTLIndirectCommandBuffer> c = [d newIndirectCommandBufferWithDescriptor:cd maxCommandCount:N options:MTLResourceStorageModePrivate], c2 = [d newIndirectCommandBufferWithDescriptor:cd maxCommandCount:N options:0];
        id<MTLArgumentEncoder> a = [f newArgumentEncoderWithBufferIndex:0]; id<MTLBuffer> ab = [d newBufferWithLength:MAX(a.encodedLength, 16) options:0]; [a setArgumentBuffer:ab offset:0]; [a setIndirectCommandBuffer:c atIndex:0];
        memset(r, 0, N * 1024); id<MTLCommandBuffer> b = [q commandBuffer]; id<MTLBlitCommandEncoder> z = [b blitCommandEncoder]; [z resetCommandsInBuffer:c withRange:NSMakeRange(0, N)]; [z endEncoding];
        id<MTLComputeCommandEncoder> x = [b computeCommandEncoder]; [x setComputePipelineState:p]; [x setBuffer:ab offset:0 atIndex:0]; [x setBuffer:o offset:0 atIndex:1]; [x useResource:c usage:MTLResourceUsageWrite]; [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(4, 1, 1)]; [x endEncoding];
        if (copy) { z = [b blitCommandEncoder]; [z copyIndirectCommandBuffer:c sourceRange:NSMakeRange(0, N) destination:c2 destinationIndex:0]; [z endEncoding]; }
        [b commit]; [b waitUntilCompleted]; check(!b.error, [name stringByAppendingString:@": encoding on the GPU"].UTF8String); if (b.error) return printf("%s\n", b.error.localizedDescription.UTF8String), 1;
        // the CPU's own commands in the same buffer still run, and so does ordinary work behind it
        b = [q commandBuffer]; x = [b computeCommandEncoder]; [x setComputePipelineState:work]; [x setBuffer:o offset:0 atIndex:0]; [x executeCommandsInBuffer:copy ? c2 : c withRange:NSMakeRange(0, compute ? N : 0)]; [x dispatchThreads:MTLSizeMake(N * 256, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; [x endEncoding]; [b commit]; [b waitUntilCompleted];
        int bad = b.error != nil; for (uint32_t i = 0; i < N * 256; i++) bad |= r[i] != i * 3 + 1;
        check(!bad, [name stringByAppendingString:@": the work after it"].UTF8String);
    }
    printf("%d checks, %d failed\n", total, failed); return failed != 0;
} }
