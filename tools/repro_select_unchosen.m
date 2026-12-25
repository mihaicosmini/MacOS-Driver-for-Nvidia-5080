// A pointer the shader did not choose must not be read. Runs on the card, so it is not part of the host tests.
//   clang -fobjc-arc -framework Metal -framework Foundation -framework IOKit tools/repro_select_unchosen.m -o /tmp/r
//   /tmp/r pick 0      faults the channel without the select guard; "pick 1", "pick 3", "null_arm 0" and "null_arm 2" are controls
// NM_TEST_PLUGIN=<path> loads that plugin instead of the installed one.
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/message.h>
#include <dlfcn.h>
static id<MTLDevice> device(void){const char*p=getenv("NM_TEST_PLUGIN");if(!p)return MTLCreateSystemDefaultDevice();if(!dlopen(p,RTLD_NOW|RTLD_LOCAL)){puts(dlerror());exit(3);}
 io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("NVAccel"));return ((id(*)(id,SEL,mach_port_t))objc_msgSend)([NSClassFromString(@"NVMTLDevice") alloc],NSSelectorFromString(@"initWithAcceleratorPort:"),s);}
static NSString*S=@"#include <metal_stdlib>\nusing namespace metal;\n"
"kernel void pick(device const uint*a [[buffer(0)]],device const uint*b [[buffer(1)]],constant uint&n [[buffer(2)]],device uint*o [[buffer(3)]],uint i [[thread_position_in_grid]]){"
" bool c=(n==0); uint k=(n<<10)-1024u; device const uint*p=c?a:b+k; uint s=0; for(uint j=0;j<4;j++) s=s*31+p[(i+j)&15]; o[i]=s;}\n"
"kernel void null_arm(device const uint*a [[buffer(0)]],constant uint&n [[buffer(2)]],device uint*o [[buffer(3)]],uint i [[thread_position_in_grid]]){"
" device const uint*p=n?a+(n-1):(device const uint*)nullptr; uint s=7; if(p) s=p[i&15]; o[i]=s;}\n";
int main(int c,char**v){@autoreleasepool{id<MTLDevice>d=device();NSError*e=nil;id<MTLLibrary>l=[d newLibraryWithSource:S options:nil error:&e];if(!l){puts(e.description.UTF8String);return 2;}
 NSString*fn=@(v[1]);uint32_t n=atoi(v[2]);id<MTLComputePipelineState>ps=[d newComputePipelineStateWithFunction:[l newFunctionWithName:fn] error:&e];if(!ps){printf("pipeline: %s\n",e.localizedDescription.UTF8String);return 2;}
 id<MTLBuffer>a=[d newBufferWithLength:4096 options:0],b=[d newBufferWithLength:65536 options:0],o=[d newBufferWithLength:256 options:0];uint32_t*A=a.contents,*B=b.contents,*O=o.contents;for(int i=0;i<1024;i++)A[i]=i*7+1;for(int i=0;i<16384;i++)B[i]=i*13+5;
 id<MTLCommandBuffer>cb=[[d newCommandQueue] commandBuffer];id<MTLComputeCommandEncoder>x=[cb computeCommandEncoder];[x setComputePipelineState:ps];[x setBuffer:a offset:0 atIndex:0];if([fn isEqual:@"pick"])[x setBuffer:b offset:0 atIndex:1];[x setBytes:&n length:4 atIndex:2];[x setBuffer:o offset:0 atIndex:3];
 [x dispatchThreads:MTLSizeMake(64,1,1) threadsPerThreadgroup:MTLSizeMake(32,1,1)];[x endEncoding];[cb commit];[cb waitUntilCompleted];if(cb.error){printf("%s %u: GPU ERROR %s\n",v[1],n,cb.error.localizedDescription.UTF8String);return 1;}
 int bad=0;for(int i=0;i<64;i++){uint32_t w;if([fn isEqual:@"pick"]){uint32_t*p=n==0?A:B+((n<<10)-1024);w=0;for(int j=0;j<4;j++)w=w*31+p[(i+j)&15];}else w=n?A[n-1+(i&15)]:7;if(O[i]!=w)bad++;}
 printf("%s %u: %s (%d wrong)\n",v[1],n,bad?"BAD":"ok",bad);return bad!=0;}}
