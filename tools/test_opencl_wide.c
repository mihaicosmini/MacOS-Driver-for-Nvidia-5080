// cc -O1 -I plugin tools/test_opencl_wide.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_opencl.c.
#include "nvmtl_opencl_wide.h"
static int failed;
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define K(body) "@k.l = internal unnamed_addr addrspace(3) global [4 x <8 x i32>] undef, align 32\n\ndefine void @__entry_k(ptr addrspace(1) %0) {\n" body "  ret void\n}\n"
#define P "ptr addrspace(1) "
static void one(const char *what, const char *in, const char *out) {
    char *g = nvmtl_opencl_wide(in), *again = g ? nvmtl_opencl_wide(g) : NULL; const int good = g && strstr(g, out) && !again;
    ok(what, good); if (!good) printf("%s\n", g ? g : "(unchanged)"); free(g); free(again);
}
int main(void) {
    one("a load of 8", K("  %5 = load <8 x float>, " P "%p, align 32, !tbaa !4\n"),
        "{\n  %nvmtl.wide0.v0 = load <4 x float>, " P "%p, align 16\n  %nvmtl.wide0.p1 = getelementptr inbounds <4 x float>, " P "%p, i64 1\n  %nvmtl.wide0.v1 = load <4 x float>, " P "%nvmtl.wide0.p1, align 16\n"
        "  %5 = shufflevector <4 x float> %nvmtl.wide0.v0, <4 x float> %nvmtl.wide0.v1, <8 x i32> <i32 0, i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7>\n  ret void\n");
    one("a load of 16 is put together in pairs", K("  %5 = load <16 x i8>, " P "%p, align 1\n"),
        "align 1\n  %nvmtl.wide0.w0 = shufflevector <4 x i8> %nvmtl.wide0.v0, <4 x i8> %nvmtl.wide0.v1, <8 x i32> <i32 0, i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7>\n  %nvmtl.wide0.w1 = shufflevector <4 x i8> %nvmtl.wide0.v2, <4 x i8> %nvmtl.wide0.v3, "
        "<8 x i32> <i32 0, i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7>\n  %5 = shufflevector <8 x i8> %nvmtl.wide0.w0, <8 x i8> %nvmtl.wide0.w1, <16 x i32> <i32 0, ");
    one("a store", K("  store <8 x i16> %v, " P "%p, align 16\n"),
        "{\n  %nvmtl.wide0.v0 = shufflevector <8 x i16> %v, <8 x i16> poison, <4 x i32> <i32 0, i32 1, i32 2, i32 3>\n  store <4 x i16> %nvmtl.wide0.v0, " P "%p, align 8\n  %nvmtl.wide0.p1 = getelementptr inbounds <4 x i16>, " P "%p, i64 1\n"
        "  %nvmtl.wide0.v1 = shufflevector <8 x i16> %v, <8 x i16> poison, <4 x i32> <i32 4, i32 5, i32 6, i32 7>\n  store <4 x i16> %nvmtl.wide0.v1, " P "%nvmtl.wide0.p1, align 8\n  ret void\n");
    one("a constant is stored", K("  store <8 x i32> <i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7, i32 8>, " P "%p, align 32\n"), "shufflevector <8 x i32> <i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7, i32 8>, <8 x i32> poison, <4 x i32> <i32 4, i32 5, i32 6, i32 7>\n");
    one("a volatile store", K("  store volatile <8 x i64> %v, " P "%p, align 64\n"), "  store volatile <4 x i64> %nvmtl.wide0.v1, " P "%nvmtl.wide0.p1, align 32\n");
    one("an address in a constant", K("  %5 = load <8 x i32>, ptr addrspace(3) getelementptr inbounds ([4 x <8 x i32>], ptr addrspace(3) @k.l, i64 0, i64 1), align 32\n"), "  %nvmtl.wide0.v1 = load <4 x i32>, ptr addrspace(3) %nvmtl.wide0.p1, align 16\n");
    one("the type in that address", K("  %5 = load <8 x i32>, ptr addrspace(3) getelementptr inbounds ([4 x <8 x i32>], ptr addrspace(3) @k.l, i64 0, i64 1), align 32\n"), "load <4 x i32>, ptr addrspace(3) getelementptr inbounds ([4 x [2 x <4 x i32>]], ptr addrspace(3) @k.l, i64 0, i64 1), align 16\n");
    one("an element of a buffer", K("  %a = getelementptr inbounds <8 x float>, " P "%0, i64 %i\n"), "  %a = getelementptr inbounds [2 x <4 x float>], " P "%0, i64 %i\n");
    one("one component of it", K("  %a = getelementptr inbounds <16 x half>, " P "%0, i64 %i, i64 9\n"), "  %a = getelementptr inbounds [16 x half], " P "%0, i64 %i, i64 9\n");
    one("a local array and a variable", K("  %a = getelementptr inbounds [4 x <8 x i32>], ptr addrspace(3) @k.l, i64 0, i64 %i\n  %t = alloca [2 x <16 x float>], align 64\n"), "global [4 x [2 x <4 x i32>]] undef, align 32\n");
    one("their addresses", K("  %a = getelementptr inbounds [4 x <8 x i32>], ptr addrspace(3) @k.l, i64 0, i64 %i\n  %t = alloca [2 x <16 x float>], align 64\n"), "  %a = getelementptr inbounds [4 x [2 x <4 x i32>]], ptr addrspace(3) @k.l, i64 0, i64 %i\n  %t = alloca [2 x [4 x <4 x float>]], align 64\n");
    ok("arithmetic stays", !nvmtl_opencl_wide("\ndefine void @__entry_k() {\n  %a = add <8 x i32> %b, splat (i32 9)\n  %c = extractelement <8 x i32> %a, i32 3\n  ret void\n}\n"));
    ok("Metal shaders are left alone", !nvmtl_opencl_wide("\ndefine void @k(ptr addrspace(1) %0) {\n  %5 = load <8 x float>, ptr addrspace(1) %0, align 32\n  ret void\n}\n"));
    ok("empty", !nvmtl_opencl_wide("")); ok("null", !nvmtl_opencl_wide(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
