#!/bin/bash
# check_foreign_llvm.sh: OpenGL in an app whose DYLD_LIBRARY_PATH holds a libLLVM.dylib of its own, as the Android Emulator
# has. The app must draw the same as without it. Needs the driver and a card, so it is not one of the host tests.
# NM_TEST_PLUGIN=<path to a built plugin> tests that one (its nvmtl-air-dis beside it) instead of the installed one.
set -u
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir "$T/foreign"; cp "$(dirname "${NM_TEST_PLUGIN:-/Library/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver}")"/air-runtime/*.dylib "$T/foreign/" || exit 2
cat > "$T/gl.c" <<'C'
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <stdio.h>
static GLuint shader(GLenum type, const char *s) { GLuint x = glCreateShader(type); glShaderSource(x, 1, &s, 0); glCompileShader(x); return x; }
int main(void) {
    CGLPixelFormatAttribute a[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core, kCGLPFAAccelerated, 0 };
    CGLPixelFormatObj p; GLint n; CGLContextObj c; GLuint f, r, v, g = 0; unsigned char x[4] = { 0 };
    if (CGLChoosePixelFormat(a, &p, &n) || !p || CGLCreateContext(p, 0, &c)) { puts("no OpenGL context"); return 2; }
    CGLSetCurrentContext(c); glGenFramebuffers(1, &f); glGenRenderbuffers(1, &r); glBindFramebuffer(GL_FRAMEBUFFER, f); glBindRenderbuffer(GL_RENDERBUFFER, r);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 64, 64); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, r);
    glViewport(0, 0, 64, 64); glGenVertexArrays(1, &v); glBindVertexArray(v); g = glCreateProgram();
    glAttachShader(g, shader(GL_VERTEX_SHADER, "#version 410 core\nvoid main(){gl_Position=vec4(float(gl_VertexID&1)*4.-1.,float(gl_VertexID>>1)*4.-1.,0.,1.);}"));
    glAttachShader(g, shader(GL_FRAGMENT_SHADER, "#version 410 core\nout vec4 o;void main(){o=vec4(.2,.8,.4,1.);}"));
    glLinkProgram(g); glUseProgram(g); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES, 0, 3);
    glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, x); printf("got %d %d %d, want 51 204 102\n", x[0], x[1], x[2]);
    return x[0] != 51 || x[1] != 204 || x[2] != 102;
}
C
cat > "$T/use.m" <<'M'
// Gives this process the classes of NM_TEST_PLUGIN in place of the installed plugin's
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <dlfcn.h>
static Class ours;
static id make(Class c, SEL s) { return class_createInstance(ours, 0); }
__attribute__((constructor)) static void use(void) {
    const char *p = getenv("NM_TEST_PLUGIN"); if (!p) return;
    if (!dlopen(p, RTLD_NOW | RTLD_LOCAL)) { puts(dlerror()); _exit(3); }
    ours = objc_getClass("NVMTLDevice"); NSBundle *b = [NSBundle bundleWithPath:@"/Library/GPUBundles/NVMTLDriver.bundle"]; [b load];
    if (b.principalClass != ours) class_addMethod(object_getClass(b.principalClass), @selector(alloc), (IMP)make, "@@:");
}
M
clang -w "$T/gl.c" -framework OpenGL -o "$T/gl" && clang -fobjc-arc -w -dynamiclib "$T/use.m" -framework Foundation -o "$T/use.dylib" || exit 2
failed=0
for foreign in "" "$T/foreign"; do
    out=$(env ${NM_TEST_PLUGIN:+DYLD_INSERT_LIBRARIES="$T/use.dylib"} ${foreign:+DYLD_LIBRARY_PATH="$foreign"} NVMTL_PROCESS_ENV=1 perl -e 'alarm 25; exec @ARGV' "$T/gl" 2>/dev/null); rc=$?
    [ $rc = 0 ] && s=ok || { s=FAIL; failed=1; }
    echo "$s ${foreign:+with another libLLVM}${foreign:-alone}: ${out:-ended with $rc}" | sed "s|$T/foreign||"
done
exit $failed
