// cc -O1 -I plugin tools/test_cube_integers.c -o /tmp/t && /tmp/t
// The text of the rewrite. What the shaders sample is checked on the card by tools/check_cube_integers.m.
#include "nvmtl_cube_integers.h"
static int failed;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
#define OLD(r, kind, sampler, slice) "  " r " = tail call <4 x i32> @air.sample_texture_cube" kind ".v4i32(ptr addrspace(1) readonly captures(none) %x, ptr addrspace(2) readonly captures(none) " sampler ", <3 x float> %d, " slice "i1 true, float %l, i32 0) #3\n"
#define NEW(r, kind, bits) "  " r " = tail call { <4 x i" bits ">, i8 } @air.sample_texture_cube" kind ".v4i" bits "(ptr addrspace(1) %x, ptr addrspace(2) @__air_sampler_state, <3 x float> %d, i1 true, float %l, float 0.0, i32 0) #3\n"
#define MODULE(body) "; head\ndefine void @k(ptr addrspace(1) %x, <3 x float> %d, float %l) #0 {\n" body "  ret void\n}\n!7 = !{i32 1}\n"
int main(void) {
    char *g = nvmtl_cube_integers(MODULE(OLD("%1", ".u", "@__air_sampler_state.58", "")));
    check("the sample is float, its bits are integers", g && strstr(g, "  %nvmtl.ci1 = tail call <4 x float> @air.sample_texture_cube.v4f32(ptr addrspace(1) readonly captures(none) %x, ptr addrspace(2) readonly captures(none) @__air_sampler_state.58, <3 x float> %d, i1 true, float %l, i32 0) #3\n  %1 = bitcast <4 x float> %nvmtl.ci1 to <4 x i32>\n"));
    check("its declaration", count(g, "\ndeclare <4 x float> @air.sample_texture_cube.v4f32(ptr addrspace(1), ptr addrspace(2), <3 x float>, i1, float, i32)\n") == 1 && strstr(g, "\n!7 = !{i32 1}\n")); free(g);
    g = nvmtl_cube_integers(MODULE(OLD("%1", ".s", "@__air_sampler_state.58", "") OLD("%2", ".s", "@__air_sampler_state.58", "")));
    check("two samples, one declaration", count(g, "call <4 x float> ") == 2 && count(g, "declare ") == 1 && strstr(g, "  %2 = bitcast <4 x float> %nvmtl.ci2 to <4 x i32>\n")); free(g);
    g = nvmtl_cube_integers(MODULE(OLD("%1", "_array.u", "@__air_sampler_state.58", "i32 %a, ")));
    check("a cube array", g && strstr(g, "@air.sample_texture_cube_array.v4f32(ptr addrspace(1) readonly") && strstr(g, "declare <4 x float> @air.sample_texture_cube_array.v4f32(ptr addrspace(1), ptr addrspace(2), <3 x float>, i32, i1, float, i32)\n")); free(g);
    g = nvmtl_cube_integers(MODULE(NEW("%1", ".u", "32")));
    check("with a residency code", g && strstr(g, "%nvmtl.ci1 = tail call { <4 x float>, i8 } @") && strstr(g, "  %1 = insertvalue { <4 x i32>, i8 } %nvmtl.ci1.p, i8 %nvmtl.ci1.r, 1\n") && strstr(g, "i1, float, float, i32)\n")); free(g);
    g = nvmtl_cube_integers(MODULE(NEW("%1", ".s", "16")));
    check("16 bits", g && strstr(g, "%nvmtl.ci1.v = trunc <4 x i32> %nvmtl.ci1.w to <4 x i16>\n") && strstr(g, "%1 = insertvalue { <4 x i16>, i8 } ")); free(g);
    check("a sampler that is an argument", !nvmtl_cube_integers(MODULE(OLD("%1", ".u", "%s", ""))));
    check("a cube of floats", !nvmtl_cube_integers(MODULE("  %1 = tail call <4 x float> @air.sample_texture_cube.v4f32(ptr addrspace(1) %x, ptr addrspace(2) @__air_sampler_state, <3 x float> %d, i1 true, float %l, i32 0)\n")));
    check("nothing", !nvmtl_cube_integers("") && !nvmtl_cube_integers(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
