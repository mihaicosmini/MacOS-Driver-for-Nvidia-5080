#!/usr/bin/env python3
"""The lists nvmtl_constant_array reads from Metal are freed with their last user (plugin/nvmtl_constant_arrays.h).
Runs on Metal's own MTLFunctionConstantValues; needs macOS, not the card."""
import os, subprocess, sys, tempfile

if sys.platform != "darwin":
    print("skipped: needs macOS"); sys.exit(0)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = r'''
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include "nvmtl_constant_arrays.h"
static long made, freed;
static void count(const char *name, SEL init) {
    Class c = objc_getClass(name); Method i = class_getInstanceMethod(c, init), d = class_getInstanceMethod(c, sel_registerName("dealloc"));
    if (!c || !i || !d) { printf("%s has changed\n", name); exit(2); }
    id (*wasInit)(id, SEL, const void *, NSUInteger, uintptr_t) = (void *)method_getImplementation(i); void (*wasDealloc)(id, SEL) = (void *)method_getImplementation(d);
    method_setImplementation(i, imp_implementationWithBlock(^id(__unsafe_unretained id o, const void *v, NSUInteger t, uintptr_t k) { made++; return wasInit(o, init, v, t, k); }));
    method_setImplementation(d, imp_implementationWithBlock(^(__unsafe_unretained id o) { freed++; wasDealloc(o, sel_registerName("dealloc")); }));
}
int main(void) {
    count("MTLIndexedConstantValue", sel_registerName("initWithValue:type:index:"));
    count("MTLNamedConstantValue", sel_registerName("initWithValue:type:name:"));
    int bad = 0;
    @autoreleasepool {
        for (int n = 0; n < 100; n++) @autoreleasepool {
            MTLFunctionConstantValues *v = [MTLFunctionConstantValues new];
            for (int k = 0; k < 20; k++) { int x = n * 100 + k; [v setConstantValue:&x type:MTLDataTypeInt atIndex:k]; [v setConstantValue:&x type:MTLDataTypeInt withName:[NSString stringWithFormat:@"c%d", k]]; }
            for (NSString *s in @[ @"newIndexedConstantArray", @"newNamedConstantArray" ]) {
                __attribute__((objc_precise_lifetime)) NSArray *a = nvmtl_constant_array(v, s); v = v; long sum = 0;
                for (id x in a) sum += **(int **)((char *)(__bridge void *)x + ivar_getOffset(class_getInstanceVariable([x class], "_data")));
                if (a.count != 20 || sum != 20l * n * 100 + 190) { bad++; printf("%s: %lu values, sum %ld\n", s.UTF8String, (unsigned long)a.count, sum); }
            }
        }
        if (nvmtl_constant_array(nil, @"newIndexedConstantArray") || nvmtl_constant_array(@"x", @"newIndexedConstantArray")) { bad++; puts("a list from nothing"); }
    }
    printf("%ld values made, %ld left\n", made, made - freed);
    return bad || made < 4000 || made != freed;
}
'''
with tempfile.TemporaryDirectory() as t:
    src, exe = os.path.join(t, "t.m"), os.path.join(t, "t")
    open(src, "w").write(SOURCE)
    subprocess.run(["xcrun", "clang", "-fobjc-arc", "-O1", "-w", "-I", os.path.join(ROOT, "plugin"), "-framework", "Metal",
                    "-framework", "Foundation", src, "-o", exe], check=True)
    r = subprocess.run([exe], capture_output=True, text=True, env={**os.environ, "MallocScribble": "1"})
print(r.stdout, end="")
print("ok" if r.returncode == 0 else "FAILED (%d)" % r.returncode)
sys.exit(r.returncode != 0)
