// cc -O1 -I plugin tools/test_air_addresses.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_buffer_addresses.m.
#include "nvmtl_air_addresses.h"
static int failed;
#define TYPES "\n%struct.T = type { i32, <3 x float>, [4 x i16], [2 x <4 x half>] }\n%struct.K = type <{ i8, i32 }>\n"
#define KERNEL "define void @k(ptr addrspace(1) noundef \"a\" %r, ptr addrspace(1) %o, ptr addrspace(2) %c, i64 %i, i32 %n) #0 {\nentry:\n"
#define END "  ret void\n}\n"
#define META "\n!air.kernel = !{!0}\n!0 = !{ptr @k, !1, !2}\n"
static void eq(const char *what, const char *body, const char *want) {
    char in[4096], out[4096]; snprintf(in, sizeof in, "%s%s%s%s%s", TYPES, KERNEL, body, END, META); snprintf(out, sizeof out, "%s%s%s%s%s", TYPES, KERNEL, want ? want : "", END, META);
    char *g = nvmtl_air_addresses(in); const int ok = want ? g && !strcmp(g, out) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    free(g);
}
static void size(const char *type, uint64_t want) { uint64_t a; const char *p = type; const uint64_t n = nvmtl_ad_size(TYPES, &p, &a, 0); if (n != want || (want && *p)) { failed++; printf("FAIL size of %s: %llu\n", type, (unsigned long long)n); } }
#define AT(x, v) "  %nvmtl.at." x " = " v "\n"
int main(void) {
    size("i32", 4); size("i1", 1); size("<3 x float>", 16); size("<3 x i16>", 8); size("[3 x <3 x half>]", 24); size("%struct.T", 64); size("%struct.K", 5); size("{ i8, i64 }", 16); size("ptr addrspace(2)", 8); size("target(\"x\")", 0);
    eq("a distance", "  %p = getelementptr inbounds i32, ptr addrspace(1) %o, i64 %i\n  %a = ptrtoint ptr addrspace(1) %p to i64\n  %b = ptrtoint ptr addrspace(1) %o to i64\n  %d = sub i64 %a, %b\n",
       AT("o", "ptrtoint ptr addrspace(1) %o to i64") "  %p = getelementptr inbounds i32, ptr addrspace(1) %o, i64 %i\n  %nvmtl.ad0.m = mul i64 %i, 4\n  %nvmtl.ad0.s = add i64 %nvmtl.at.o, %nvmtl.ad0.m\n" AT("p", "add i64 %nvmtl.ad0.s, 0")
       "  %a = add i64 %nvmtl.at.p, 0\n  %b = ptrtoint ptr addrspace(1) %o to i64\n  %d = sub i64 %a, %b\n");
    eq("a member, a narrow index", "  %p = getelementptr inbounds nuw %struct.T, ptr addrspace(1) %o, i32 %n, i32 3, i64 1\n  %a = ptrtoint ptr addrspace(1) %p to i64\n",
       AT("o", "ptrtoint ptr addrspace(1) %o to i64") "  %p = getelementptr inbounds nuw %struct.T, ptr addrspace(1) %o, i32 %n, i32 3, i64 1\n  %nvmtl.ad0.w = sext i32 %n to i64\n  %nvmtl.ad0.m = mul i64 %nvmtl.ad0.w, 64\n"
       "  %nvmtl.ad0.s = add i64 %nvmtl.at.o, %nvmtl.ad0.m\n  %nvmtl.ad1.s = add i64 %nvmtl.ad0.s, 48\n" AT("p", "add i64 %nvmtl.ad1.s, 0") "  %a = add i64 %nvmtl.at.p, 0\n");
#define LOOP "  br label %l\n\nl:\n  %q = phi ptr addrspace(1) [ %o, %entry ], [ %m, %l ]\n"
#define STEP "  %m = getelementptr i8, ptr addrspace(1) %q, i64 -4\n"
    eq("a loop and an order", LOOP STEP "  %t = icmp ult ptr addrspace(1) %o, %m\n  br i1 %t, label %l, label %e\n\ne:\n",
       AT("o", "ptrtoint ptr addrspace(1) %o to i64") LOOP AT("q", "phi i64 [ %nvmtl.at.o, %entry ], [ %nvmtl.at.m, %l ]") STEP "  %nvmtl.ad0.s = add i64 %nvmtl.at.q, -4\n" AT("m", "add i64 %nvmtl.ad0.s, 0")
       "  %t = icmp slt i64 %nvmtl.at.o, %nvmtl.at.m\n  br i1 %t, label %l, label %e\n\ne:\n");
    eq("a pointer written to memory", "  %p = getelementptr i8, ptr addrspace(2) %c, i64 8\n  store ptr addrspace(2) %p, ptr addrspace(1) %r, align 8, !tbaa !9\n",
       "  %p = getelementptr i8, ptr addrspace(2) %c, i64 8\n  %nvmtl.ad0.s = ptrtoint ptr addrspace(2) %c to i64\n  %nvmtl.ad1.s = add i64 %nvmtl.ad0.s, 8\n  %nvmtl.ad2.p = inttoptr i64 %nvmtl.ad1.s to ptr addrspace(1)\n  store ptr addrspace(1) %nvmtl.ad2.p, ptr addrspace(1) %r, align 8, !tbaa !9\n");
    eq("the number of an argument written to memory", "  %a = ptrtoint ptr addrspace(1) %o to i64\n  store i64 %a, ptr addrspace(1) %r, align 8\n", "  %a = ptrtoint ptr addrspace(1) %o to i64\n  store ptr addrspace(1) %o, ptr addrspace(1) %r, align 8\n");
    eq("a distance written to memory stays a number", "  %a = ptrtoint ptr addrspace(1) %o to i64\n  %d = sub i64 %a, %i\n  store i64 %d, ptr addrspace(1) %r, align 8\n", NULL);
    eq("the order of two buffers", "  %t = icmp ult ptr addrspace(1) %o, %r\n", NULL);
    eq("equality", "  %p = getelementptr i8, ptr addrspace(1) %o, i64 8\n  %t = icmp eq ptr addrspace(1) %o, %p\n", NULL);
    eq("a pointer read from memory", "  %q = load ptr addrspace(1), ptr addrspace(1) %o, align 8\n  %p = getelementptr i8, ptr addrspace(1) %q, i64 8\n  %a = ptrtoint ptr addrspace(1) %p to i64\n", NULL);
    eq("an argument stored as it is", "  store ptr addrspace(1) %o, ptr addrspace(1) %r, align 8\n", NULL);
    eq("nothing", "", NULL);
    char *g = nvmtl_air_addresses(TYPES KERNEL "  %p = getelementptr i8, ptr addrspace(1) %o, i64 8\n  %a = ptrtoint ptr addrspace(1) %p to i64\n" END); if (g) { failed++; puts("FAIL a function that is not an entry point"); free(g); }
    if (nvmtl_air_addresses("") || nvmtl_air_addresses(NULL)) { failed++; puts("FAIL empty"); }
    printf("%d failed\n", failed); return failed != 0;
}
