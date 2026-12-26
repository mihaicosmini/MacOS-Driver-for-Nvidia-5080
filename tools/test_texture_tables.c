// cc -O1 -I plugin tools/test_texture_tables.c -o /tmp/t && /tmp/t
// The text of the rewrite. What the shaders read is checked on the card by tools/check_texture_tables.m.
#include "nvmtl_texture_tables.h"
static int failed;
#define TYPES "\n%struct.E = type { ptr, ptr }\n%struct.T = type { [2 x %struct.E] }\n%\"struct.metal::sampler\" = type { ptr addrspace(2) }\n%\"struct.metal::texture2d\" = type { ptr addrspace(1) }\n"
#define END "!1 = !{!\"air.sampler\"}\n"
#define MAIN(args) "\ndefine <4 x float> @main0(" args ") #0 {\nentry:\n"
#define TWO "ptr byval([2 x ptr addrspace(1)]) %t, ptr byval([2 x ptr addrspace(2)]) %s, i32 %i"
#define GEP(name, from, i, m) "  " name " = getelementptr inbounds %struct.T, ptr " from ", i64 0, i32 0, i64 " i ", i32 " m "\n"
#define FILL "  %e = alloca %struct.T, align 8\n  %0 = bitcast ptr %e to ptr\n  call void @llvm.lifetime.start.p0(i64 32, ptr nonnull %0) #5\n  store ptr %t, ptr %0, align 8\n" \
    GEP("%a", "%e", "0", "1") "  store ptr %s, ptr %a, align 8\n" \
    "  %t1 = getelementptr inbounds [2 x ptr addrspace(1)], ptr %t, i64 0, i64 1\n" GEP("%b", "%e", "1", "0") "  store ptr %t1, ptr %b, align 8\n" \
    "  %s1 = getelementptr inbounds [2 x ptr addrspace(2)], ptr %s, i64 0, i64 1\n" GEP("%c", "%e", "1", "1") "  store ptr %s1, ptr %c, align 8\n"
#define FILLED "  %nvmtl.tv.0 = load ptr addrspace(1), ptr %t, align 8\n  %nvmtl.tv.1 = load ptr addrspace(2), ptr %s, align 8\n" \
    "  %t1 = getelementptr inbounds [2 x ptr addrspace(1)], ptr %t, i64 0, i64 1\n  %nvmtl.tv.2 = load ptr addrspace(1), ptr %t1, align 8\n" \
    "  %s1 = getelementptr inbounds [2 x ptr addrspace(2)], ptr %s, i64 0, i64 1\n  %nvmtl.tv.3 = load ptr addrspace(2), ptr %s1, align 8\n"
#define LOADS(from, i) GEP("%x", from, i, "0") "  %p = load ptr, ptr %x, align 8\n" GEP("%y", from, i, "1") "  %q = load ptr, ptr %y, align 8\n" \
    "  %u = getelementptr inbounds %\"struct.metal::texture2d\", ptr %p, i64 0, i32 0\n  %tex = load ptr addrspace(1), ptr %u, align 8\n" \
    "  %w = getelementptr inbounds %\"struct.metal::sampler\", ptr %q, i64 0, i32 0\n  %smp = load ptr addrspace(2), ptr %w, align 8\n"
#define SAMPLE(name, t, s) "  " name " = call <4 x float> @air.sample_x(ptr addrspace(1) readonly " t ", ptr addrspace(2) " s ", i1 true) #4\n"
#define RET "  ret <4 x float> %r\n}\n"
#define HELPER(args) "\ndefine internal fastcc <4 x float> @h(" args ") #1 {\nentry:\n"
#define TABLE "ptr noundef align 8 dereferenceable(32) %e"
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_texture_tables(in); const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    free(g);
}
int main(void) {
    eq("a table handed to a helper", TYPES MAIN(TWO) FILL "  %r = call fastcc <4 x float> @h(i32 %i, " TABLE ") #6\n" RET HELPER("i32 %i, " TABLE) LOADS("%e", "1") SAMPLE("%r", "%tex", "%smp") RET END,
       TYPES MAIN(TWO) FILLED "  %r = call fastcc <4 x float> @h(i32 %i, ptr addrspace(1) %nvmtl.tv.0, ptr addrspace(2) %nvmtl.tv.1, ptr addrspace(1) %nvmtl.tv.2, ptr addrspace(2) %nvmtl.tv.3) #6\n" RET
       HELPER("i32 %i, ptr addrspace(1) %nvmtl.tp.e.0, ptr addrspace(2) %nvmtl.tp.e.1, ptr addrspace(1) %nvmtl.tp.e.2, ptr addrspace(2) %nvmtl.tp.e.3") SAMPLE("%r", "%nvmtl.tp.e.2", "%nvmtl.tp.e.3") RET END);
    eq("an index known on the card", TYPES MAIN(TWO) FILL "  %j = zext i32 %i to i64\n" LOADS("%e", "%j") SAMPLE("%r", "%tex", "%smp") RET END,
       TYPES MAIN(TWO) FILLED "  %j = zext i32 %i to i64\n  %nvmtl.tt1.c0 = icmp eq i64 %j, 0\n" SAMPLE("%nvmtl.tt1.0", "%nvmtl.tv.0", "%nvmtl.tv.1") SAMPLE("%nvmtl.tt1.1", "%nvmtl.tv.2", "%nvmtl.tv.3")
       "  %r = select i1 %nvmtl.tt1.c0, <4 x float> %nvmtl.tt1.0, <4 x float> %nvmtl.tt1.1\n" RET END);
#define ONE MAIN("ptr addrspace(1) %tex, ptr readonly byval([1 x ptr addrspace(2)]) captures(none) %s")
    eq("an array of one sampler", TYPES ONE "  %g = getelementptr inbounds [1 x ptr addrspace(2)], ptr %s, i64 0, i64 0\n  %smp = load ptr addrspace(2), ptr %g, align 8\n" SAMPLE("%r", "%tex", "%smp") RET END,
       TYPES MAIN("ptr addrspace(1) %tex, ptr addrspace(2) %s") SAMPLE("%r", "%tex", "%s") RET END);
    eq("a table that stays in one function", TYPES MAIN(TWO) FILL LOADS("%e", "1") SAMPLE("%r", "%tex", "%smp") RET END, NULL);
    eq("an entry written twice", TYPES MAIN(TWO) FILL "  store ptr %s, ptr %c, align 8\n  %r = call fastcc <4 x float> @h(" TABLE ")\n" RET HELPER(TABLE) LOADS("%e", "1") SAMPLE("%r", "%tex", "%smp") RET END, NULL);
    eq("an entry written in a loop", TYPES MAIN(TWO) FILL "  br label %l\n\nl:\n" GEP("%z", "%e", "%j", "0") "  store ptr %t1, ptr %z, align 8\n  %r = call fastcc <4 x float> @h(" TABLE ")\n" RET HELPER(TABLE) LOADS("%e", "1") SAMPLE("%r", "%tex", "%smp") RET END, NULL);
    eq("an entry past the end", TYPES MAIN(TWO) FILL "  %r = call fastcc <4 x float> @h(" TABLE ")\n" RET HELPER(TABLE) LOADS("%e", "2") SAMPLE("%r", "%tex", "%smp") RET END, NULL);
    eq("a write at an index known on the card", TYPES MAIN(TWO) FILL "  %j = zext i32 %i to i64\n" LOADS("%e", "%j") "  call void @air.write_x(ptr addrspace(1) %tex, i32 0)\n  ret <4 x float> zeroinitializer\n}\n" END, NULL);
    eq("a table stored elsewhere", TYPES MAIN(TWO) FILL "  %k = alloca i64, align 8\n  %n = ptrtoint ptr %e to i64\n  %r = call fastcc <4 x float> @h(" TABLE ")\n" RET HELPER(TABLE) LOADS("%e", "1") SAMPLE("%r", "%tex", "%smp") RET END, NULL);
    eq("no sampler in the module", TYPES ONE RET, NULL);
    eq("nothing", "", NULL); if (nvmtl_texture_tables(NULL)) failed++;
    printf("%d failed\n", failed); return failed != 0;
}
