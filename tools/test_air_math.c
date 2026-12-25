// cc -O1 -I plugin tools/test_air_math.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_math_functions.py.
#include "nvmtl_air_math.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define HEAD "target triple = \"air64\"\n\ndefine void @k(i32 %0) {\n"
#define TAIL "  ret void\n}\n\n"
#define META "attributes #0 = { nounwind }\n\n!air.kernel = !{!0}\n"
static char *run(const char *call, const char *decl) {
    char t[1024]; snprintf(t, sizeof t, "%s%s%sdeclare %s\n%s", HEAD, call, TAIL, decl, META);
    char *g = nvmtl_air_math(t), *again = g ? nvmtl_air_math(g) : NULL;
    if (again) { ok("a second pass changes nothing", 0); free(again); }
    return g;
}
int main(void) {
    char *g = run("  %1 = tail call fast float @air.fast_tanh.f32(float %a) #0\n", "float @air.fast_tanh.f32(float) local_unnamed_addr #0");
    ok("the call is renamed", count(g, "%1 = tail call fast float @nvmtl.fast_tanh.f32(float %a) #0\n") == 1);
    ok("the function is there once", count(g, "define internal float @nvmtl.fast_tanh.f32(float %a) {\n") == 1);
    ok("it calls the original, declared once", count(g, "call float @air.fast_tanh.f32(float %c)") == 1 && count(g, "declare float @air.fast_tanh.f32(float)\n") == 1);
    ok("before the attributes", g && strstr(g, "define internal") < strstr(g, "attributes #0") && strstr(g, META)); free(g);
    g = run("  %1 = call <3 x half> @air.asinh.v3f16(<3 x half> %a)\n", "<3 x half> @air.asinh.v3f16(<3 x half>)");
    ok("vector of half: vector, half and float functions", count(g, "define internal <3 x half> @nvmtl.asinh.v3f16(") == 1 && count(g, "define internal half @nvmtl.asinh.f16(") == 1 && count(g, "define internal float @nvmtl.asinh.f32(") == 1);
    ok("with what they call", count(g, "declare float @air.asinh.f32(float)\n") == 1 && count(g, "declare float @air.log.f32(float)\n") == 1 && count(g, "v3f16(<3 x half>)\n") == 0); free(g);
    g = run("  %1 = call float @air.sinh.f32(float %a)\n", "float @air.exp.f32(float)\ndeclare float @air.sinh.f32(float)");
    ok("a declared helper is not declared twice", count(g, "declare float @air.exp.f32(") == 1); free(g);
    g = run("  %1 = call <2 x float> @air.fast_sinpi.v2f32(<2 x float> %a)\n", "<2 x float> @air.fast_sinpi.v2f32(<2 x float>)");
    ok("sinpi of a vector goes to the native scalar", count(g, "call float @air.fast_sinpi.f32(float %a1)") == 1 && count(g, "declare float @air.fast_sinpi.f32(float)\n") == 1); free(g);
    g = run("  %1 = call <2 x half> @air.ldexp.v2f16(<2 x half> %a, <2 x i32> %b)\n", "<2 x half> @air.ldexp.v2f16(<2 x half>, <2 x i32>)");
    ok("ldexp keeps its integer operand", count(g, "@nvmtl.ldexp.f16(half %a, i32 %b) {") == 1 && count(g, "declare float @air.ldexp.f32(float, i32)\n") == 1); free(g);
    static const char *const native[] = { "float @air.sin.f32(float)", "float @air.fast_sinpi.f32(float)", "float @air.ldexp.f32(float, i32)", "float @air.atan.f32(float)", "float @air.fast_tan.f32(float)" };
    for (size_t i = 0; i < sizeof native / sizeof *native; i++) { g = run("", native[i]); ok(native[i], !g); free(g); }
    ok("null", !nvmtl_air_math(NULL)); g = nvmtl_air_math(""); ok("empty", !g); free(g);
    printf("%d failed\n", failed); return failed != 0;
}
