// cc -O1 -I plugin tools/test_opencl_calls.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_opencl.c.
#include "nvmtl_opencl_calls.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define L(n) "ptr addrspace(3) %" #n
#define G(n) "ptr addrspace(1) %" #n
#define PLACES(a, b, c, d, e, f, g, h, i, j) "ptr addrspace(2) %" #a ", ptr addrspace(1) %" #b ", ptr addrspace(2) %" #c ", <3 x i32> %" #d ", <3 x i32> %" #e ", <3 x i32> %" #f ", <3 x i32> %" #g ", <3 x i32> %" #h ", <3 x i32> %" #i ", <3 x i32> %" #j
#define LOOP "define ptr addrspace(3) @gld_air.async_wg_copy.p3i32.p1i32(" L(0) ", " G(1) ", i64 %2, " L(3) ", " PLACES(4, 5, 6, 7, 8, 9, 10, 11, 12, 13) ") #0 {\nentry:\n" \
    "  %14 = call i16 @air.get_local_id.i16(i16 0)\n  %15 = call i16 @air.get_local_size.i16(i16 1)\n  %16 = icmp sgt i16 %15, %14\n  br i1 %16, label %loop, label %exit\n\n" \
    "loop:                    ; preds = %loop, %entry\n  %17 = phi i16 [ %14, %entry ], [ %15, %loop ]\n  br i1 %16, label %loop, label %exit\n\nexit:\n  ret " L(3) "\n}\n\n"
#define HANDS "define internal ptr addrspace(3) @_Z21async_work_group_copyPU7CLlocaliPU8CLglobalKim9ocl_event(ptr addrspace(2) %0, ptr addrspace(3) noundef %1, " G(2) ", i64 noundef %3, " L(4) ", " PLACES(5, 6, 7, 8, 9, 10, 11, 12, 13, 14) ") #1 {\n" \
    "  %16 = call ptr addrspace(3) @gld_air.async_wg_copy.p3i32.p1i32(" L(1) ", " G(2) ", i64 %3, " L(4) ", " PLACES(5, 6, 7, 8, 9, 10, 11, 12, 13, 14) ")\n  ret " L(16) "\n}\n\n"
#define CALL "  %e = call ptr addrspace(3) @_Z21async_work_group_copyPU7CLlocaliPU8CLglobalKim9ocl_event(ptr addrspace(2) %0, ptr addrspace(3) getelementptr inbounds ([4 x i32], ptr addrspace(3) @k.l, i64 0, i64 1), " G(1) ", i64 4, ptr addrspace(3) null, " PLACES(2, 3, 4, 5, 6, 7, 8, 9, 10, 11) ") #2\n"
#define KERNEL(label, body) "\ndefine internal void @k(ptr addrspace(2) %0, " G(1) ", " PLACES(2, 3, 4, 5, 6, 7, 8, 9, 10, 11) ") {\n" label body "  ret void\n}\n\n"
#define DECLARES "\ndeclare i16 @air.get_local_id.i16(i16)\n\ndeclare i16 @air.get_local_size.i16(i16)\n"
#define META "attributes #0 = { nounwind }\n\n!air.kernel = !{!0}\n"
int main(void) {
    char *g = nvmtl_opencl_calls(DECLARES LOOP HANDS KERNEL("entry:\n", CALL) META);
    ok("a copy: both functions and the declarations go", g && !strstr(g, "async_w") && !strstr(g, "@air.get_local_"));
    ok("its place comes from the third and fifth vector", strstr(g, "%nvmtl.async0.w14 = extractelement <3 x i32> %7, i32 0\n") && strstr(g, "%nvmtl.async0.w15 = extractelement <3 x i32> %9, i32 1\n") && strstr(g, "%nvmtl.async0.15 = trunc i32 %nvmtl.async0.w15 to i16\n"));
    ok("its blocks", strstr(g, "  br label %nvmtl.async0.entry\nnvmtl.async0.entry:\n") && strstr(g, "[ %nvmtl.async0.14, %nvmtl.async0.entry ], [ %nvmtl.async0.15, %nvmtl.async0.loop ]") && strstr(g, "\n  br label %nvmtl.async0.done\nnvmtl.async0.done:\n  %e = bitcast ptr addrspace(3) null to ptr addrspace(3)\n  ret void\n}\n"));
    char *again = nvmtl_opencl_calls(g); ok("a second time changes nothing", !again); free(again); free(g);
    g = nvmtl_opencl_calls(DECLARES LOOP HANDS KERNEL("entry:\n", "  br label %body\n\nbody:\n  %n = phi i32 [ 0, %entry ], [ 1, %body ]\n" CALL "  br i1 true, label %body, label %out\n\nout:\n  %m = phi i32 [ %n, %body ]\n") META);
    ok("the edges of the block that was split", g && strstr(g, "%n = phi i32 [ 0, %entry ], [ 1, %nvmtl.async0.done ]") && strstr(g, "%m = phi i32 [ %n, %nvmtl.async0.done ]")); free(g);
    g = nvmtl_opencl_calls(DECLARES LOOP HANDS KERNEL("", CALL "  br label %out\n\nout:\n  %m = phi i32 [ 5, %12 ]\n") META);
    ok("a first block without a label", g && strstr(g, "%m = phi i32 [ 5, %nvmtl.async0.done ]")); free(g);
    g = nvmtl_opencl_calls(DECLARES LOOP HANDS KERNEL("entry:\n", CALL CALL "  br label %out\n\nout:\n  %m = phi i32 [ 5, %entry ]\n") META);
    ok("two in one block", g && count(g, "nvmtl.async1.done:\n") == 1 && strstr(g, "%m = phi i32 [ 5, %nvmtl.async1.done ]")); free(g);
    ok("a loop that asks for something else is left alone", !nvmtl_opencl_calls(DECLARES "define ptr addrspace(3) @gld_air.async_wg_copy.p3i32.p1i32(" L(0) ") {\nentry:\n  ret " L(0) "\n}\n" HANDS KERNEL("entry:\n", CALL) META));
    g = nvmtl_opencl_calls("\ndeclare i2 @llvm.bitreverse.i2(i2) #1\n\ndefine internal void @f(i32 %1) {\n  %13 = trunc i32 %1 to i2\n  %14 = tail call i2 @llvm.bitreverse.i2(i2 %13) #7\n  ret void\n}\n\n" META);
    ok("a fence", g && strstr(g, "%nvmtl.wide14 = zext i2 %13 to i32\n") && strstr(g, "%nvmtl.down14 = lshr i32 %nvmtl.back14, 30\n  %14 = trunc i32 %nvmtl.down14 to i2\n") && count(g, "declare i32 @llvm.bitreverse.i32(i32)\n") == 1); free(g);
    ok("32 bits are left alone", !nvmtl_opencl_calls("define void @f(i32 %1) {\n  %2 = call i32 @llvm.bitreverse.i32(i32 %1)\n  ret void\n}\n" META));
    g = nvmtl_opencl_calls("define void @f(" G(0) ") {\n  tail call void @llvm.prefetch.p1(" G(0) ", i32 0, i32 3, i32 1)\n  ret void\n}\n\ndeclare void @llvm.prefetch.p1(ptr addrspace(1) captures(none), i32 immarg, i32 immarg, i32 immarg) #5\n" META);
    ok("prefetch", g && !strstr(g, "prefetch") && strstr(g, "{\n  ret void\n}\n")); free(g);
    ok("nothing to do", !nvmtl_opencl_calls("define void @k() {\n  ret void\n}\n" META)); ok("empty", !nvmtl_opencl_calls("")); ok("null", !nvmtl_opencl_calls(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
