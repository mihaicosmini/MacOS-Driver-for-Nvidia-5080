// cc -O1 -I plugin tools/test_select_guard.c -o /tmp/t && /tmp/t
#include "nvmtl_select_guard.h"
static int failed;
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_select_guard(in);
    const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    if (g) { char *again = nvmtl_select_guard(g); if (again) { printf("FAIL %s: rewritten twice\n", what); failed++; free(again); } }
    free(g);
}
#define F "define void @f(ptr addrspace(1) %0) {\n"
#define G "  %7 = getelementptr inbounds i8, ptr addrspace(1) %2, i64 %6\n"
#define I(n, c, a, b) "  %nvmtl.idx." #n " = select i1 " c ", i64 " a ", i64 " b "\n"
#define P(n, t) "  %nvmtl.ptr." #n " = getelementptr " t ", ptr addrspace(1) %2, i64 %nvmtl.idx." #n "\n"
#define Z "  %9 = load i8, ptr addrspace(1) %8\n  ret void\n}\n"
int main(void) {
    eq("the second pointer is indexed", F G "  %5 = add i32 1, 2\n  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z,
       F G "  %5 = add i32 1, 2\n" I(0, "%3", "0", "%6") P(0, "inbounds i8") "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %nvmtl.ptr.0\n" Z);
    eq("the first pointer is indexed", F G "  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) %0, !tbaa !1\n" Z,
       F G I(0, "%3", "%6", "0") P(0, "inbounds i8") "  %8 = select i1 %3, ptr addrspace(1) %nvmtl.ptr.0, ptr addrspace(1) %0, !tbaa !1\n" Z);
    eq("both are indexed", F G "  %17 = getelementptr i32, ptr addrspace(1) %2, i64 %16\n  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) %17\n" Z,
       F G "  %17 = getelementptr i32, ptr addrspace(1) %2, i64 %16\n" I(0, "%3", "%6", "0") P(0, "inbounds i8") I(1, "%3", "0", "%16") P(1, "i32")
       "  %8 = select i1 %3, ptr addrspace(1) %nvmtl.ptr.0, ptr addrspace(1) %nvmtl.ptr.1\n" Z);
    eq("the pointer keeps its other uses", F G "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n  store i8 0, ptr addrspace(1) %7\n" Z,
       F G I(0, "%3", "0", "%6") P(0, "inbounds i8") "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %nvmtl.ptr.0\n  store i8 0, ptr addrspace(1) %7\n" Z);
    eq("two functions, two selects", F G "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z F G "  %8 = select i1 %4, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z,
       F G I(0, "%3", "0", "%6") P(0, "inbounds i8") "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %nvmtl.ptr.0\n" Z
       F G I(1, "%4", "0", "%6") P(1, "inbounds i8") "  %8 = select i1 %4, ptr addrspace(1) %0, ptr addrspace(1) %nvmtl.ptr.1\n" Z);
    eq("a constant index", F "  %7 = getelementptr i8, ptr addrspace(1) %2, i64 4\n  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z, NULL);
    eq("two indices", F "  %7 = getelementptr [4 x i8], ptr addrspace(2) %2, i64 0, i64 %6\n  %8 = select i1 %3, ptr addrspace(2) %0, ptr addrspace(2) %7\n" Z, NULL);
    eq("a local array", F "  %7 = getelementptr i8, ptr %2, i64 %6\n  %8 = select i1 %3, ptr %0, ptr %7\n" Z, NULL);
    eq("defined in another function", F G "  ret void\n}\n" F "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z, NULL);
    eq("a longer name", F "  %77 = getelementptr i8, ptr addrspace(1) %2, i64 %6\n  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z, NULL);
    eq("a select of values", F G "  %8 = select i1 %3, i64 0, i64 %7\n" Z, NULL);
    eq("a constant condition", F G "  %8 = select i1 true, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z, NULL);
    eq("null pointer arm", F G "  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) null\n" Z, NULL);
    eq("empty", "", NULL); eq("null", NULL, NULL);
    printf("%d failed\n", failed); return failed != 0;
}
