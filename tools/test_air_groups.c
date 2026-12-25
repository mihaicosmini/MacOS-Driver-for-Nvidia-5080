// cc -O1 -I plugin tools/test_air_groups.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_group_functions.m.
#include "nvmtl_air_groups.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
static char *run(const char *call, const char *decl, const char *stage) {
    char t[1024]; snprintf(t, sizeof t, "target triple = \"air64\"\n\ndefine void @k(i32 %%0) {\n%s  ret void\n}\n\ndeclare %s\nattributes #0 = { nounwind }\n\n!air.%s = !{!0}\n", call, decl, stage);
    char *g = nvmtl_air_groups(t), *again = g ? nvmtl_air_groups(g) : NULL;
    if (again) { ok("a second pass changes nothing", 0); free(again); }
    return g;
}
int main(void) {
    char *g = run("  %1 = call <3 x i16> @air.simd_product.s.v3i16(<3 x i16> %a) #0\n", "<3 x i16> @air.simd_product.s.v3i16(<3 x i16>) #0", "kernel");
    ok("simd_product is added and called", count(g, "define internal <3 x i16> @nvmtl.simd_product.s.v3i16(<3 x i16> %x0) {") == 1 && count(g, "%1 = call <3 x i16> @nvmtl.simd_product.s.v3i16(") == 1 && !strstr(g ? g : "", "@air.simd_product"));
    ok("with its helpers, once", count(g, "define internal i16 @nvmtl.nth_bit(") == 1 && count(g, "declare <3 x i16> @air.simd_shuffle.s.v3i16(<3 x i16>, i16)\n") == 1 && count(g, "declare i32 @air.popcount.i32(i32)\n") == 1);
    ok("the identity of a vector", count(g, "<3 x i16> <i16 1, i16 1, i16 1>") == 5); free(g);
    g = run("", "float @air.simd_prefix_exclusive_product.f32(float)\ndeclare float @air.simd_prefix_inclusive_product.f32(float)\ndeclare i32 @air.popcount.i32(i32)", "kernel");
    ok("two functions share the helpers", count(g, "@nvmtl.nth_bit(i32 %m, i32 %k) {") == 1 && count(g, "declare i32 @air.popcount.i32(") == 1 && count(g, "define internal float") == 2); free(g);
    g = run("", "i32 @air.quad_max.s.i32(i32)", "kernel"); ok("quad_max in a kernel", count(g, "define internal i32 @nvmtl.quad_max.s.i32(") == 1); free(g);
    g = run("", "i32 @air.quad_max.s.i32(i32)", "fragment"); ok("not in a fragment function", !g); free(g);
    g = run("  %1 = call float @air.atomic.global.load.f32(ptr addrspace(1) %p, i32 0, i32 2, i1 true)\n", "float @air.atomic.global.load.f32(ptr addrspace(1), i32, i32, i1)", "fragment");
    ok("atomic load of a float", count(g, "= call float @nvmtl.atomic.global.load.f32(ptr addrspace(1) %p, i32 0, i32 2, i1 true)") == 1 && count(g, "declare i32 @air.atomic.global.load.i32(") == 1); free(g);
    static const char *const native[] = { "i32 @air.atomic.global.load.i32(ptr addrspace(1), i32, i32, i1)", "float @air.simd_sum.f32(float)", "float @air.simd_shuffle_rotate_down.f32(float, i16)", "float @air.quad_broadcast.f32(float, i16)", "i64 @air.simd_product.s.i64(i64)" };
    for (size_t i = 0; i < sizeof native / sizeof *native; i++) { g = run("", native[i], "kernel"); ok(native[i], !g); free(g); }
    ok("null", !nvmtl_air_groups(NULL)); g = nvmtl_air_groups(""); ok("empty", !g); free(g);
    printf("%d failed\n", failed); return failed != 0;
}
