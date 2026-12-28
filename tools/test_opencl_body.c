// cc -O1 -I plugin tools/test_opencl_body.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_opencl.c.
#include "nvmtl_opencl_body.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define ENTRY(n) "\ndefine void @__entry_" #n "(ptr addrspace(1) %0, ptr addrspace(2) %1) #0 {\ngldPluginBody:\n  %2 = load i32, ptr addrspace(2) %1, align 4\n  call void @\"#internal_main\"(ptr addrspace(2) undef, ptr addrspace(1) %0, i32 %2)\n  ret void\n}\n"
#define MAIN "\ndefine void @\"#internal_main\"(ptr addrspace(2) %0, ptr addrspace(1) readonly captures(none) %1, i32 %2) #0 {\nentry:\n  call void @k(ptr addrspace(2) %0, ptr addrspace(1) %1, i32 %2)\n  ret void\n}\n"
#define K(body) "\ndefine internal void @k(ptr addrspace(2) %0, ptr addrspace(1) noundef align 4 %1, i32 noundef %2) #1 {\n" body "}\n"
#define ONE "entry:\n  %3 = getelementptr <4 x i8>, ptr addrspace(1) %1, i32 %2\n  store <4 x i8> zeroinitializer, ptr addrspace(1) %3, align 4\n  ret void\n"
#define META "\nattributes #0 = { nounwind }\n\n!air.kernel = !{!0}\n!0 = !{ptr @__entry_a}\n"
int main(void) {
    char *g = nvmtl_opencl_body(ENTRY(a) MAIN K(ONE) META);
    ok("a single block goes on in the entry function", g && strstr(g, "gldPluginBody:\n  %2 = load i32, ptr addrspace(2) %1, align 4\n  %nvmtl.body1.3 = getelementptr <4 x i8>, ptr addrspace(1) %0, i32 %2\n  store <4 x i8> zeroinitializer, ptr addrspace(1) %nvmtl.body1.3, align 4\n  ret void\n}\n"));
    ok("the functions nothing calls any more go", g && !strstr(g, "internal_main") && !strstr(g, "@k(") && strstr(g, META + 1));
    char *again = nvmtl_opencl_body(g); ok("a second time changes nothing", !again); free(again); free(g);
    g = nvmtl_opencl_body(ENTRY(a) MAIN K("entry:\n  %c = icmp eq i32 %2, 0\n  br i1 %c, label %out, label %more\n\nmore:             ; preds = %entry\n  br label %out\n\nout:\n  %p = phi i32 [ 1, %entry ], [ %2, %more ]\n  ret void\n") META);
    ok("several blocks", g && strstr(g, "  br label %nvmtl.body1.entry\nnvmtl.body1.entry:\n  %nvmtl.body1.c = icmp eq i32 %2, 0\n") && strstr(g, "\nnvmtl.body1.more:") && strstr(g, "%nvmtl.body1.p = phi i32 [ 1, %nvmtl.body1.entry ], [ %2, %nvmtl.body1.more ]\n")); free(g);
    g = nvmtl_opencl_body(ENTRY(a) MAIN K("entry:\n  call void @h(i32 %2)\n  ret void\n") "\ndefine internal void @h(i32 %0) {\n  ret void\n}\n" META);
    ok("what the kernel itself calls stays a call", g && strstr(g, "  call void @h(i32 %2)\n  ret void\n}\n") && strstr(g, "define internal void @h(")); free(g);
    g = nvmtl_opencl_body(ENTRY(a) MAIN K(ONE) "\ndefine internal void @other() {\n  call void @k(ptr addrspace(2) undef, ptr addrspace(1) undef, i32 0)\n  ret void\n}\n" META);
    ok("a function with another caller stays", g && count(g, "define internal void @k(") == 1 && !strstr(g, "internal_main")); free(g);
    g = nvmtl_opencl_body(ENTRY(a) MAIN K("entry:\n  %s = alloca %struct.S, align 4\n  ret void\n") META);
    ok("a type keeps its name", g && strstr(g, "%nvmtl.body1.s = alloca %struct.S, align 4\n")); free(g);
    ok("Metal kernels are left alone", !nvmtl_opencl_body("\ndefine void @k(ptr addrspace(1) %0) {\n  call void @f(ptr addrspace(1) %0)\n  ret void\n}\n" META));
    ok("nothing to do", !nvmtl_opencl_body(META)); ok("empty", !nvmtl_opencl_body("")); ok("null", !nvmtl_opencl_body(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
