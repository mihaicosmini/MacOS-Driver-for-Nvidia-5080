// cc -O1 -I plugin tools/test_sampler_arrays.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_sampler_arrays.m.
#include "nvmtl_sampler_arrays.h"
static int failed;
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_sampler_arrays(in); const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    if (g) { char *again = nvmtl_sampler_arrays(g); if (again) { printf("FAIL %s: rewritten twice\n", what); failed++; free(again); } }
    free(g);
}
#define S "%\"struct.metal::sampler\""
#define D(n) "define void @k(ptr addrspace(1) %t, ptr readonly byval([" n " x ptr addrspace(2)]) captures(none) %q, i64 %i) #0 {\nentry:\n"
#define CAST "  %e = bitcast ptr %q to ptr\n"
#define GEP(n, b, i) "  %p = getelementptr inbounds [" n " x " S "], ptr " b ", i64 0, i64 " i ", i32 0\n"
#define LOAD "  %s = load ptr addrspace(2), ptr %p, align 8, !tbaa.struct !21\n"
#define END "  ret void\n}\n"
#define ONE(n, b, k, c) "  %nvmtl.sa1.p" k " = getelementptr inbounds [" n " x " S "], ptr " b ", i64 0, i64 " k ", i32 0\n  %nvmtl.sa1.v" k " = load ptr addrspace(2), ptr %nvmtl.sa1.p" k ", align 8\n" c
#define IS(k) "  %nvmtl.sa1.c" k " = icmp eq i64 %i, " k "\n"
#define R "{ <4 x float>, i8 }"
#define SAMPLE(r, s) "  " r " = tail call " R " @air.sample_texture_2d.v4f32(ptr addrspace(1) %t, ptr addrspace(2) readonly captures(none) " s ", <2 x float> zeroinitializer) #3\n"
#define GET(x, r, j) "  " x " = extractvalue " R " " r ", " j "\n"
int main(void) {
    eq("two samplers", D("2") CAST GEP("2", "%e", "%i") LOAD SAMPLE("%0", "%s") GET("%1", "%0", "0") END,
       D("2") CAST GEP("2", "%e", "%i") ONE("2", "%e", "0", IS("0")) ONE("2", "%e", "1", "") SAMPLE("%nvmtl.sa2.x0", "%nvmtl.sa1.v0") SAMPLE("%nvmtl.sa2.x1", "%nvmtl.sa1.v1")
       GET("%nvmtl.sa3.x0", "%nvmtl.sa2.x0", "0") GET("%nvmtl.sa3.x1", "%nvmtl.sa2.x1", "0")
       "  %1 = select i1 %nvmtl.sa1.c0, <4 x float> %nvmtl.sa3.x0, <4 x float> %nvmtl.sa3.x1\n" END);
    eq("three samplers, the second element, no bitcast", D("3") GEP("3", "%q", "%i") LOAD SAMPLE("%0", "%s") GET("%1", "%0", "1") END,
       D("3") GEP("3", "%q", "%i") ONE("3", "%q", "0", IS("0")) ONE("3", "%q", "1", IS("1")) ONE("3", "%q", "2", "")
       SAMPLE("%nvmtl.sa2.x0", "%nvmtl.sa1.v0") SAMPLE("%nvmtl.sa2.x1", "%nvmtl.sa1.v1") SAMPLE("%nvmtl.sa2.x2", "%nvmtl.sa1.v2")
       GET("%nvmtl.sa3.x0", "%nvmtl.sa2.x0", "1") GET("%nvmtl.sa3.x1", "%nvmtl.sa2.x1", "1") GET("%nvmtl.sa3.x2", "%nvmtl.sa2.x2", "1")
       "  %nvmtl.sa3.s1 = select i1 %nvmtl.sa1.c1, i8 %nvmtl.sa3.x1, i8 %nvmtl.sa3.x2\n  %1 = select i1 %nvmtl.sa1.c0, i8 %nvmtl.sa3.x0, i8 %nvmtl.sa3.s1\n" END);
#define LOD(r, s) "  " r " = call float @air.calculate_clamped_lod_texture_2d(ptr addrspace(1) %t, ptr addrspace(2) " s ")\n"
    eq("a call that returns a number", D("2") GEP("2", "%q", "%i") LOAD LOD("%0", "%s") END, D("2") GEP("2", "%q", "%i") ONE("2", "%q", "0", IS("0")) ONE("2", "%q", "1", "")
       LOD("%nvmtl.sa2.x0", "%nvmtl.sa1.v0") LOD("%nvmtl.sa2.x1", "%nvmtl.sa1.v1") "  %0 = select i1 %nvmtl.sa1.c0, float %nvmtl.sa2.x0, float %nvmtl.sa2.x1\n" END);
    eq("a sampler that is stored", D("2") GEP("2", "%q", "%i") LOAD "  store ptr addrspace(2) %s, ptr %x, align 8\n" END, NULL);
    eq("a sampler in a phi", D("2") GEP("2", "%q", "%i") LOAD "  %z = phi ptr addrspace(2) [ %s, %a ], [ %y, %b ]\n" END, NULL);
    eq("a phi above the load", D("2") "  %z = phi ptr addrspace(2) [ %s, %a ], [ %y, %b ]\n" GEP("2", "%q", "%i") LOAD END, NULL);
    eq("a result that is returned whole", D("2") GEP("2", "%q", "%i") LOAD SAMPLE("%0", "%s") "  ret " R " %0\n}\n", NULL);
    eq("a constant index", D("2") GEP("2", "%q", "1") LOAD END, NULL);
    eq("another array", D("2") GEP("2", "%other", "%i") LOAD END, NULL);
    eq("another count", D("4") GEP("2", "%q", "%i") LOAD END, NULL);
    eq("the argument of another function", D("2") END "define void @m(i64 %i) {\n" GEP("2", "%q", "%i") LOAD END, NULL);
    eq("a name that only starts alike", "define void @k(ptr byval([2 x ptr addrspace(2)]) %q2, ptr %q, i64 %i) {\n" GEP("2", "%q", "%i") LOAD END, NULL);
    eq("textures", "define void @k(ptr byval([2 x ptr addrspace(1)]) %q, i64 %i) {\n" GEP("2", "%q", "%i") LOAD END, NULL);
    eq("cut off", D("2") GEP("2", "%q", "%i") "  %s = load ptr addrspace(2), ptr %", NULL); eq("empty", "", NULL); eq("null", NULL, NULL);
    printf("%d failed\n", failed); return failed != 0;
}
