// cc -O1 -I plugin tools/test_byte_union.c -o /tmp/t && /tmp/t
#include "nvmtl_byte_union.h"
static int failed;
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_byte_union_rewrite(in);
    const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    free(g);
}
static void sel(const char *what, const char *in, const char *want) {
    char *g = nvmtl_guard_selected_index(strdup(in));
    const int ok = !strcmp(g, want ? want : in);
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g); }
    free(g);
}
#define D "%union.E = type { <4 x i32> }\n"
#define B "%union.E = type { [16 x i8] }\n"
int main(void) {
    eq("alloca and member", D "  %8 = alloca %union.E, align 16\n  %9 = getelementptr inbounds %union.E, ptr %8, i64 0, i32 0\n",
                            B "  %8 = alloca %union.E, align 16\n  %9 = getelementptr inbounds %union.E, ptr %8, i64 0, i32 0\n");
    eq("a lane becomes its byte offset", D "  %6 = getelementptr inbounds %union.E, ptr %0, i64 0, i32 0, i64 2\n",
                                         B "  %6 = getelementptr inbounds %union.E, ptr %0, i64 0, i32 0, i64 8\n");
    eq("two digits", D "  %6 = getelementptr inbounds %union.E, ptr %0, i64 0, i32 0, i64 3",
                     B "  %6 = getelementptr inbounds %union.E, ptr %0, i64 0, i32 0, i64 12");
    eq("device memory, run-time element", D "  %6 = getelementptr inbounds %union.E, ptr addrspace(1) %0, i64 %5, i32 0, i32 1\n",
                                          B "  %6 = getelementptr inbounds %union.E, ptr addrspace(1) %0, i64 %5, i32 0, i32 4\n");
    eq("16-bit lanes", "%s = type { <8 x half> }\n  %6 = getelementptr %s, ptr %0, i64 0, i32 0, i64 7\n",
                       "%s = type { [16 x i8] }\n  %6 = getelementptr %s, ptr %0, i64 0, i32 0, i64 14\n");
    eq("a quoted name", "%\"u<a>\" = type { <2 x i64> }\n  %6 = getelementptr %\"u<a>\", ptr %0, i64 0, i32 0, i64 1\n",
                        "%\"u<a>\" = type { [16 x i8] }\n  %6 = getelementptr %\"u<a>\", ptr %0, i64 0, i32 0, i64 8\n");
    eq("a longer name is another type", D "%union.E.0 = type { <4 x i32>, i32 }\n  %1 = alloca %union.E.0, align 16\n", NULL);
    eq("one type refused, one rewritten", D "%b = type { <4 x i32> }\n  %1 = alloca %union.E, align 16\n  %2 = load %b, ptr %1\n",
                                          B "%b = type { <4 x i32> }\n  %1 = alloca %union.E, align 16\n  %2 = load %b, ptr %1\n");
    eq("unused", D, NULL);
    eq("run-time lane", D "  %6 = getelementptr inbounds %union.E, ptr %0, i64 0, i32 0, i64 %5\n", NULL);
    eq("lane out of range", D "  %6 = getelementptr inbounds %union.E, ptr %0, i64 0, i32 0, i64 4\n", NULL);
    eq("alloca without alignment", D "  %6 = alloca %union.E\n", NULL);
    eq("array of the type", D "  %6 = alloca [4 x %union.E], align 16\n", NULL);
    eq("inside another type", D "%o = type { i32, %union.E }\n  %6 = alloca %union.E, align 16\n", NULL);
    eq("whole load", D "  %6 = load %union.E, ptr %0, align 16\n", NULL);
    eq("a parameter attribute", D "define void @f(ptr byval(%union.E) %0) {\n", NULL);
    eq("12-byte vector", "%v = type { <3 x i32> }\n  %6 = alloca %v, align 16\n", NULL);
    eq("two members", "%v = type { <2 x i32>, i32 }\n  %6 = alloca %v, align 16\n", NULL);
    eq("empty", "", NULL); eq("null", NULL, NULL);
#define F "define void @f(ptr addrspace(1) %0) {\n"
#define G "  %7 = getelementptr inbounds i8, ptr addrspace(1) %2, i64 %6\n"
#define Z "  %9 = load i8, ptr addrspace(1) %8\n  ret void\n}\n"
    sel("the second pointer is indexed", F G "  %5 = add i32 1, 2\n  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z,
        F "  %5 = add i32 1, 2\n  %nvmtl.sel.7 = select i1 %3, i64 0, i64 %6\n  %7 = getelementptr inbounds i8, ptr addrspace(1) %2, i64 %nvmtl.sel.7\n"
        "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z);
    sel("the first pointer is indexed", F G "  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) %0, !tbaa !1\n" Z,
        F "  %nvmtl.sel.7 = select i1 %3, i64 %6, i64 0\n  %7 = getelementptr inbounds i8, ptr addrspace(1) %2, i64 %nvmtl.sel.7\n"
        "  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) %0, !tbaa !1\n" Z);
    sel("both are indexed: each is guarded", F G "  %17 = getelementptr i32, ptr addrspace(1) %2, i64 %16\n  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) %17\n" Z,
        F "  %nvmtl.sel.7 = select i1 %3, i64 %6, i64 0\n  %7 = getelementptr inbounds i8, ptr addrspace(1) %2, i64 %nvmtl.sel.7\n"
        "  %nvmtl.sel.17 = select i1 %3, i64 0, i64 %16\n  %17 = getelementptr i32, ptr addrspace(1) %2, i64 %nvmtl.sel.17\n"
        "  %8 = select i1 %3, ptr addrspace(1) %7, ptr addrspace(1) %17\n" Z);
    sel("used elsewhere too", F G "  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n  store i8 0, ptr addrspace(1) %7\n" Z, NULL);
    sel("a constant index", F "  %7 = getelementptr i8, ptr addrspace(1) %2, i64 4\n  %8 = select i1 %3, ptr addrspace(1) %0, ptr addrspace(1) %7\n" Z, NULL);
    sel("two indices", F "  %7 = getelementptr [4 x i8], ptr %2, i64 0, i64 %6\n  %8 = select i1 %3, ptr %0, ptr %7\n" Z, NULL);
    sel("same name in another function", F G "  ret void\n}\n" F "  %7 = load ptr, ptr %2\n  %8 = select i1 %3, ptr %0, ptr %7\n" Z, NULL);
    sel("a select of values", F "  %8 = select i1 %3, i64 0, i64 %7\n" Z, NULL);
    const char *e = "native emitter: owned InBoundsAccessChain violates its access-chain contract: index 0 into %1 (TypeStruct %2) is %3, and a struct member index must be an OpConstant of 32-bit integer type";
    if (!nvmtl_byte_union_refusal(e) || nvmtl_byte_union_refusal("other") || nvmtl_byte_union_refusal(NULL)) { puts("FAIL refusal text"); failed++; }
    printf("%d failed\n", failed); return failed != 0;
}
