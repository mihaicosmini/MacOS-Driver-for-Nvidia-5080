// cc -O1 -I plugin tools/test_vector_memory.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_vector_memory.m.
#include "nvmtl_vector_memory.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define META "attributes #0 = { nounwind }\n\n!air.kernel = !{!0}\n"
#define K(body) "define void @k() {\n" body "  ret void\n}\n" META
#define HAS(s) (g && strstr(g, s))
int main(void) {
    char *g = nvmtl_vector_memory(K("  %1 = tail call fast <4 x float> @air.vload_half.global.v4f32(i64 %conv, ptr addrspace(1) readonly captures(none) %0) #2, !alias.scope !22\n"));
    ok("a load of half4", HAS("  %nvmtl.vm0.b = mul i64 %conv, 4\n") && HAS("  %nvmtl.vm0.i3 = add i64 %nvmtl.vm0.b, 3\n  %nvmtl.vm0.p3 = getelementptr inbounds half, ptr addrspace(1) %0, i64 %nvmtl.vm0.i3\n  %nvmtl.vm0.h3 = load half, ptr addrspace(1) %nvmtl.vm0.p3, align 2\n")
        && HAS("  %1 = insertelement <4 x float> %nvmtl.vm0.r2, float %nvmtl.vm0.v3, i32 3\n  ret void\n") && !HAS("@air.v"));
    char *again = nvmtl_vector_memory(g); ok("a second time changes nothing", g && !again); free(again); free(g);
    g = nvmtl_vector_memory(K("  %x = call float @air.vload_half.local.f32(i64 7, ptr addrspace(3) %l)\n"));
    ok("a load of one", HAS("  %x = fpext half %nvmtl.vm0.h0 to float\n") && HAS("mul i64 7, 1\n")); free(g);
    g = nvmtl_vector_memory(K("  %x = call <3 x float> @air.vloada_half.private.v3f32(i64 %i, ptr %p)\n  %y = call <3 x float> @air.vload_half.private.v3f32(i64 %i, ptr %p)\n"));
    ok("three, aligned and not", HAS("%nvmtl.vm0.b = mul i64 %i, 4\n") && HAS("%nvmtl.vm1.b = mul i64 %i, 3\n") && HAS("half, ptr %p, i64 %nvmtl.vm1.i2")); free(g);
    g = nvmtl_vector_memory(K("  %x = call <2 x i8> @air.vload.constant.v2i8(i64 %i, ptr addrspace(2) getelementptr inbounds ([4 x i8], ptr addrspace(2) @t, i64 0, i64 1))\n"));
    ok("a constant address", HAS("getelementptr inbounds i8, ptr addrspace(2) getelementptr inbounds ([4 x i8], ptr addrspace(2) @t, i64 0, i64 1), i64 %nvmtl.vm0.i1\n") && HAS("align 1\n")); free(g);
    g = nvmtl_vector_memory(K("  tail call void @air.vstore_half.global.rte.v4f32(<4 x float> <float 1.000000e+00, float 2.000000e+00, float 0.000000e+00, float undef>, i64 %i, ptr addrspace(1) writeonly captures(none) %0) #2\n"));
    ok("a store of a constant vector", HAS("extractelement <4 x float> <float 1.000000e+00, float 2.000000e+00, float 0.000000e+00, float undef>, i32 3\n") && count(g, " = fptrunc float ") == 4 && count(g, "  store half ") == 4 && !HAS("@nvmtl.half_rt")); free(g);
    g = nvmtl_vector_memory(K("  call void @air.vstore_half.global.rtz.v2f32(<2 x float> noundef %v, i64 %i, ptr addrspace(1) %0)\n  call void @air.vstorea_half.global.rtz.f32(float %s, i64 %i, ptr addrspace(1) %0)\n  call void @air.vstore_half.global.rtn.f32(float %s, i64 %i, ptr addrspace(1) %0)\n"));
    ok("the other roundings, one function each", count(g, "call i16 @nvmtl.half_rtz(float ") == 3 && count(g, "call i16 @nvmtl.half_rtn(float %s)") == 1 && count(g, "define internal i16 @nvmtl.half_rt") == 2 && HAS("}\ndefine internal i16 @nvmtl.half_rtz(float %x) {\n") && HAS("  ret i16 %t\n}\nattributes #0")); free(g);
    ok("double is left", !nvmtl_vector_memory(K("  call void @air.vstore_half.global.rte.v2f64(<2 x double> %v, i64 %i, ptr addrspace(1) %0)\n")));
    ok("nothing to do", !nvmtl_vector_memory("declare <4 x float> @air.vload_half.global.v4f32(i64, ptr addrspace(1))\n" META)); ok("empty", !nvmtl_vector_memory("")); ok("null", !nvmtl_vector_memory(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
