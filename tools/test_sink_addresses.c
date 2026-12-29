// cc -O1 -I plugin tools/test_sink_addresses.c -o /tmp/t && /tmp/t
#include "nvmtl_sink_addresses.h"
static int failed;
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_sink_addresses(in);
    const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    if (g) { char *again = nvmtl_sink_addresses(g); if (again) { printf("FAIL %s: rewritten twice\n", what); failed++; free(again); } }
    free(g);
}
static void phi(const char *what, const uint32_t *w, size_t n, int want) {
    const int got = nvmtl_spirv_undef_pointer_phi(w, n);
    printf("%s %s\n", got == want ? "ok  " : "FAIL", what); failed += got != want;
}
#define F "define void @f(ptr addrspace(1) %0, i64 %1) {\n"
#define G(n, b, i) "  %" #n " = getelementptr inbounds i8, ptr addrspace(1) %" #b ", i64 %" #i "\n"
#define K(n, b, i) "  %nvmtl.sink." #n " = getelementptr inbounds i8, ptr addrspace(1) %" #b ", i64 %" #i "\n"
#define ST(p) "  store i8 0, ptr addrspace(1) %" #p ", align 1, !tbaa !3\n"
#define BR(l) "  br label %" #l "\n"
#define E "  ret void\n}\n"
#define OP(n, op) ((uint32_t)(n) << 16 | (op))
int main(void) {
    eq("used in another block", F G(3, 0, 1) BR(4) "\n4:                                                ; preds = %2\n" ST(3) E,
       F G(3, 0, 1) BR(4) "\n4:                                                ; preds = %2\n" K(0, 0, 1) ST(nvmtl.sink.0) E);
    eq("used where it is made", F G(3, 0, 1) ST(3) BR(4) "\n4:\n" E, NULL);
    eq("one copy for a block", F G(3, 0, 1) BR(4) "\n4:\n" ST(3) ST(3) E, F G(3, 0, 1) BR(4) "\n4:\n" K(0, 0, 1) ST(nvmtl.sink.0) ST(nvmtl.sink.0) E);
    eq("a copy for each block", F "entry:\n" G(a, 0, 1) BR(b.1) "\nb.1:\n" ST(a) BR(c) "\nc:\n" ST(a) E,
       F "entry:\n" G(a, 0, 1) BR(b.1) "\nb.1:\n" K(0, 0, 1) ST(nvmtl.sink.0) BR(c) "\nc:\n" K(1, 0, 1) ST(nvmtl.sink.1) E);
    eq("after the phis, which keep theirs", F G(3, 0, 1) BR(4) "\n4:\n  %5 = phi ptr addrspace(1) [ %3, %2 ], [ %5, %4 ]\n  %6 = phi i64 [ 0, %2 ], [ 1, %4 ]\n" ST(3) BR(4) "}\n",
       F G(3, 0, 1) BR(4) "\n4:\n  %5 = phi ptr addrspace(1) [ %3, %2 ], [ %5, %4 ]\n  %6 = phi i64 [ 0, %2 ], [ 1, %4 ]\n" K(0, 0, 1) ST(nvmtl.sink.0) BR(4) "}\n");
    eq("an address made from an address", F "  %3 = bitcast ptr addrspace(1) %0 to ptr addrspace(1)\n" G(4, 3, 1) BR(5) "\n5:\n" ST(4) E,
       F "  %3 = bitcast ptr addrspace(1) %0 to ptr addrspace(1)\n" G(4, 3, 1) BR(5) "\n5:\n"
       "  %nvmtl.sink.0 = bitcast ptr addrspace(1) %0 to ptr addrspace(1)\n" K(1, nvmtl.sink.0, 1) ST(nvmtl.sink.1) E);
    eq("a longer name", F G(3, 0, 1) BR(4) "\n4:\n" ST(33) E, NULL);
    eq("the same name in another function", F G(3, 0, 1) E F BR(4) "\n4:\n" ST(3) E, NULL);
    eq("a local array", F "  %3 = getelementptr inbounds i8, ptr %2, i64 %1\n" BR(4) "\n4:\n  store i8 0, ptr %3\n" E, NULL);
    eq("a name inside a string", F G(3, 0, 1) BR(4) "\n4:\n  call void @g() \"x %3\"\n" E, NULL);
    eq("cut short", F G(3, 0, 1) BR(4) "\n4:", NULL);
    eq("empty", "", NULL); eq("null", NULL, NULL);
    // header; %1 = pointer type; %2 = undef; %3 = function; %4 = phi
    uint32_t m[] = { 0x07230203, 0x10500, 0, 9, 0, OP(3, 22), 5, 32, OP(4, 32), 1, 12, 5, OP(3, 1), 1, 2, OP(5, 54), 6, 3, 0, 7, OP(7, 245), 1, 4, 2, 8, 3, 8 };
    const size_t n = sizeof m / 4;
    phi("a phi of an undefined pointer", m, n, 1);
    m[23] = 3; phi("a phi of pointers", m, n, 0); m[23] = 2;
    m[13] = 5; phi("a phi of an undefined float", m, n, 0); m[13] = 1;
    phi("cut inside the phi", m, n - 1, 0); phi("header only", m, 5, 0); phi("too short", m, 4, 0); phi("null", NULL, 9, 0);
    m[2] = 0; m[8] = OP(0, 32); phi("a word count of 0", m, n, 0); m[0] = 1; phi("not SPIR-V", m, n, 0);
    printf("%d failed\n", failed); return failed != 0;
}
