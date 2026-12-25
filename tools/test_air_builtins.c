// cc -O1 -I plugin tools/test_air_builtins.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_int_builtins.py.
#include "nvmtl_air_builtins.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define HEAD "target triple = \"air64\"\n\ndefine void @k(i32 %0) {\n"
#define TAIL "  ret void\n}\n\n"
#define META "attributes #0 = { nounwind }\n\n!air.kernel = !{!0}\n"
int main(void) {
    char *g = nvmtl_air_builtins(HEAD "  %1 = tail call i16 @air.rotate.i16(i16 %a, i16 %b) #0\n" TAIL "declare i16 @air.rotate.i16(i16, i16) local_unnamed_addr #0\n\n" META);
    ok("rotate.i16 is added", g && count(g, "define internal i16 @nvmtl.rotate.i16(i16 %a, i16 %b) {\n") == 1);
    ok("its call is renamed", g && strstr(g, "%1 = tail call i16 @nvmtl.rotate.i16(i16 %a, i16 %b) #0\n") && !strstr(g, "@air.rotate"));
    ok("it stands before the attributes", g && strstr(g, "@nvmtl.rotate.i16(i16 %a, i16 %b) {") < strstr(g, "attributes #0") && strstr(g, META));
    char *again = nvmtl_air_builtins(g); ok("a second pass changes nothing", !again); free(again); free(g);
    g = nvmtl_air_builtins(HEAD "  %1 = call <2 x i32> @air.clz.v2i32(<2 x i32> %a, i1 false)\n" TAIL "declare <2 x i32> @air.clz.v2i32(<2 x i32>, i1)\n" META);
    ok("a vector calls the native scalar", g && count(g, "call i32 @air.clz.i32(i32 %a0, i1 %i0)") == 1 && count(g, "call i32 @air.clz.i32(i32 %a1, i1 %i0)") == 1 && count(g, "declare i32 @air.clz.i32(i32, i1)\n") == 1); free(g);
    g = nvmtl_air_builtins(HEAD "  %1 = call <2 x i32> @air.clz.v2i32(<2 x i32> %a, i1 false)\n" TAIL "declare <2 x i32> @air.clz.v2i32(<2 x i32>, i1)\ndeclare i32 @air.clz.i32(i32, i1) #0\n" META);
    ok("a declared scalar is not declared twice", g && count(g, "declare i32 @air.clz.i32(") == 1); free(g);
    g = nvmtl_air_builtins(HEAD "  %1 = call <3 x i64> @air.mad_hi.s.v3i64(<3 x i64> %a, <3 x i64> %b, <3 x i64> %c)\n" TAIL
        "declare <3 x i64> @air.mad_hi.s.v3i64(<3 x i64>, <3 x i64>, <3 x i64>)\ndeclare i64 @air.mul_hi.s.i64(i64, i64)\n" META);
    ok("helpers are shared", g && count(g, "define internal i64 @nvmtl.mul_hi.s.i64(") == 1 && count(g, "define internal i64 @nvmtl.mad_hi.s.i64(") == 1 && !strstr(g, "@air.")); free(g);
    static const char *const native[] = { "i32 @air.rotate.i32(i32, i32)", "i32 @air.mul_hi.u.i32(i32, i32)", "i64 @air.clz.i64(i64, i1)", "<3 x i32> @air.reverse_bits.v3i32(<3 x i32>)",
        "i64 @air.extract_bits.u.i64(i64, i32, i32)", "<3 x i32> @air.insert_bits.s.v3i32(<3 x i32>, <3 x i32>, i32, i32)", "float @air.fmedian3.f32(float, float, float)", "i32 @air.min.s.i32(i32, i32)" };
    for (size_t i = 0; i < sizeof native / sizeof *native; i++) { char t[512]; snprintf(t, sizeof t, "%s%s%s\n%s", HEAD, TAIL "declare ", native[i], META); g = nvmtl_air_builtins(t); ok(native[i], !g); free(g); }
    g = nvmtl_air_builtins(HEAD TAIL META); ok("nothing declared", !g); free(g); ok("null", !nvmtl_air_builtins(NULL)); g = nvmtl_air_builtins(""); ok("empty", !g); free(g);
    printf("%d failed\n", failed); return failed != 0;
}
