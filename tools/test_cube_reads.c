// cc -O1 -I plugin tools/test_cube_reads.c -o /tmp/t && /tmp/t
// The text of the rewrite. What the shaders read is checked on the card by tools/check_cube_reads.m.
#include "nvmtl_cube_reads.h"
static int failed;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
#define READ(r, name, pos, face, lod, access) "  " r " = tail call { <4 x float>, i8 } @air." name ".v4f32(ptr addrspace(1) readonly %x, ptr addrspace(2) %s, " pos ", " face ", " lod ", i32 " access ") #1\n"
#define MODULE(body, meta) "; head\ndefine void @k(ptr addrspace(1) %x, <2 x i32> %p, i32 %f) #0 {\n" body "  ret void\n}\n" meta "!7 = !{i32 1}\n"
int main(void) {
    char *g = nvmtl_cube_reads(MODULE(READ("%r", "read_texture_cube", "<2 x i32> %p", "i32 %f", "i32 2", "0"), ""));
    check("a read becomes a sample", count(g, "%r = call { <4 x float>, i8 } @air.sample_texture_cube.v4f32(ptr addrspace(1) readonly %x, ptr addrspace(2) @__air_sampler_state.nvmtl_cube, <3 x float> %nvmtl.cr1.v2, i1 true, float %nvmtl.cr1.lf, float 0.0, i32 0)\n") == 1 && !strstr(g, "call { <4 x float>, i8 } @air.read_"));
    check("the size of its level", count(g, "@air.get_width_texture_cube(ptr addrspace(1) readonly %x, i32 2)") == 1);
    check("declarations, sampler and its list", count(g, "declare i32 @air.get_width_texture_cube(") == 1 && count(g, "declare { <4 x float>, i8 } @air.sample_texture_cube.v4f32(") == 1 && count(g, "\n@__air_sampler_state.nvmtl_cube = ") == 1 && strstr(g, "!air.sampler_states = !{!8}\n!8 = !{"));
    free(g);
    g = nvmtl_cube_reads(MODULE(READ("%r", "read_texture_cube", "<2 x i32> %p", "i32 %f", "i32 0", "1") READ("%q", "read_texture_cube", "<2 x i32> %p", "i32 1", "i32 0", "1"), "!air.sampler_states = !{!3}\n!3 = !{i32 0}\n"));
    check("two reads, one declaration, a list that is there", count(g, " = call { <4 x float>, i8 } @air.sample_") == 2 && count(g, "declare i32 @air.get_width") == 1 && strstr(g, "!air.sampler_states = !{!3, !8}\n")); free(g);
    g = nvmtl_cube_reads(MODULE("  %r = call { float, i8 } @air.read_depth_cube_array.i16.f32(ptr addrspace(1) %x, ptr addrspace(2) %s, i32 1, <2 x i16> %p, i16 %f, i16 2, i16 %l, i32 0)\n", ""));
    check("a depth array with 16-bit coordinates", g && strstr(g, "@air.sample_depth_cube_array.f32(ptr addrspace(1) %x, ptr addrspace(2) @__air_sampler_state.nvmtl_cube, i32 1, <3 x float> %nvmtl.cr1.v2, i32 %nvmtl.cr1.a, i1 true") && strstr(g, "%nvmtl.cr1.a = zext i16 2 to i32") && strstr(g, "uitofp i16 %nvmtl.cr1.i0")); free(g);
    check("a read_write texture", !nvmtl_cube_reads(MODULE(READ("%r", "read_texture_cube", "<2 x i32> %p", "i32 %f", "i32 0", "3"), "")));
    check("integers", !nvmtl_cube_reads(MODULE("  %r = call { <4 x i32>, i8 } @air.read_texture_cube.u.v4i32(ptr addrspace(1) %x, ptr addrspace(2) %s, <2 x i32> %p, i32 %f, i32 0, i32 0)\n", "")));
    check("a 2D texture", !nvmtl_cube_reads(MODULE("  %r = call { <4 x float>, i8 } @air.read_texture_2d.v4f32(ptr addrspace(1) %x, ptr addrspace(2) %s, <2 x i32> %p, i32 0, i32 0)\n", "")));
    check("nothing", !nvmtl_cube_reads("") && !nvmtl_cube_reads(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
