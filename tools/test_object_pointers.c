// cc -O1 -I plugin tools/test_object_pointers.c -o /tmp/t && /tmp/t
#include "nvmtl_byte_union.h"
#include "nvmtl_object_pointers.h"
static int failed;
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_object_pointers(in); const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    free(g);
}
#define T "%class.I = type { i32, ptr addrspace(2), { ptr, ptr addrspace(1) } }\n" "!8 = !{i32 0, !\"air.buffer\"}\n!9 = !{i32 1, !\"air.texture\"}\n"
#define OBJECT "  %o = alloca %class.I, align 8\n  %m = getelementptr inbounds %class.I, ptr %o, i64 0, i32 1\n"
#define STORE "  store ptr addrspace(2) %u, ptr %m, align 8\n"
#define MAIN "define void @f(ptr addrspace(2) %u, ptr addrspace(2) %w) {\nentry:\n"
#define HELPER "define internal fastcc void @g(ptr nonnull %this) #1 {\nentry:\n  %0 = getelementptr inbounds %class.I, ptr %this, i64 0, i32 1\n"
#define LOAD "  %1 = load ptr addrspace(2), ptr %0, align 8\n"
#define USE(p) "  %2 = getelementptr inbounds float, ptr addrspace(2) " p ", i64 3\n"
#define END "  ret void\n}\n"
#define CALL "  call fastcc void @g(ptr nonnull %o) #2\n"
#define CALLED(v) "  call fastcc void @g(ptr nonnull %o, ptr addrspace(2) " v ") #2\n"
#define HANDED "define internal fastcc void @g(ptr nonnull %this, ptr addrspace(2) %nvmtl.op.0) #1 {\nentry:\n  %0 = getelementptr inbounds %class.I, ptr %this, i64 0, i32 1\n"
#define G HELPER LOAD USE("%1") END
int main(void) {
    eq("a member a method reads", T MAIN OBJECT STORE CALL END G, T MAIN OBJECT STORE CALLED("%u") END HANDED LOAD USE("%nvmtl.op.0") END);
    eq("the method ahead of its caller", T G MAIN OBJECT STORE CALL END, T HANDED LOAD USE("%nvmtl.op.0") END MAIN OBJECT STORE CALLED("%u") END);
    eq("a call in a branch", T MAIN OBJECT STORE "  br i1 %c, label %a, label %b\na:\n" CALL "  br label %b\nb:\n" END G,
       T MAIN OBJECT STORE "  br i1 %c, label %a, label %b\na:\n" CALLED("%u") "  br label %b\nb:\n" END HANDED LOAD USE("%nvmtl.op.0") END);
    eq("through a second method", T MAIN OBJECT STORE CALL END "define internal void @g(ptr %t) {\n  call void @h(ptr %t)\n" END "define internal void @h(ptr %this) {\n  %0 = getelementptr %class.I, ptr %this, i64 0, i32 1\n" LOAD USE("%1") END,
       T MAIN OBJECT STORE CALLED("%u") END "define internal void @g(ptr %t, ptr addrspace(2) %nvmtl.op.1) {\n  call void @h(ptr %t, ptr addrspace(2) %nvmtl.op.1)\n" END
       "define internal void @h(ptr %this, ptr addrspace(2) %nvmtl.op.0) {\n  %0 = getelementptr %class.I, ptr %this, i64 0, i32 1\n" LOAD USE("%nvmtl.op.0") END);
    eq("a place in a buffer", T MAIN OBJECT "  %z = getelementptr inbounds float, ptr addrspace(2) %u, i64 4\n  store ptr addrspace(2) %z, ptr %m, align 8\n" CALL END G,
       T MAIN OBJECT "  %z = getelementptr inbounds float, ptr addrspace(2) %u, i64 4\n  store ptr addrspace(2) %z, ptr %m, align 8\n" CALLED("%z") END HANDED LOAD USE("%nvmtl.op.0") END);
    eq("lifetime marks", T MAIN OBJECT "  call void @llvm.lifetime.start.p0(i64 32, ptr nonnull %o)\n" STORE CALL END G,
       T MAIN OBJECT "  call void @llvm.lifetime.start.p0(i64 32, ptr nonnull %o)\n" STORE CALLED("%u") END HANDED LOAD USE("%nvmtl.op.0") END);
    // Anything that can write the member, or a caller that cannot tell what it holds, leaves the module alone
    eq("a kernel", T MAIN OBJECT STORE CALL END G "!air.kernel = !{!1}\n", NULL);
    eq("a texture", T MAIN OBJECT "  store ptr addrspace(2) %w, ptr %m, align 8\n" CALL END G, NULL);
    eq("stored twice", T MAIN OBJECT STORE "  store ptr addrspace(2) %w, ptr %m, align 8\n" CALL END G, NULL);
    eq("stored behind the call", T MAIN OBJECT CALL STORE END G, NULL);
    eq("stored in a branch", T MAIN OBJECT "  br i1 %c, label %a, label %b\na:\n" STORE "  br label %b\nb:\n" CALL END G, NULL);
    eq("never stored", T MAIN OBJECT "  store ptr addrspace(2) %u, ptr %elsewhere, align 8\n" CALL END G, NULL);
    eq("the method writes it", T MAIN OBJECT STORE CALL END HELPER LOAD USE("%1") "  store ptr addrspace(2) %2, ptr %0, align 8\n" END, NULL);
    eq("another method writes it", T MAIN OBJECT STORE "  call void @h(ptr %o)\n" CALL END G "define internal void @h(ptr %this) {\n  %0 = getelementptr %class.I, ptr %this, i64 0, i32 1\n  store ptr addrspace(2) null, ptr %0, align 8\n" END, NULL);
    eq("the member's address goes elsewhere", T MAIN OBJECT STORE "  call void @air.unknown(ptr %m)\n" CALL END G, NULL);
    eq("the object is copied over", T MAIN OBJECT STORE "  call void @llvm.memcpy.p0.p0.i64(ptr %o, ptr %q, i64 32, i1 false)\n" CALL END G, NULL);
    eq("the object is written as bytes", T MAIN OBJECT STORE "  %y = getelementptr inbounds i8, ptr %o, i64 8\n  store i64 %c, ptr %y, align 8\n" CALL END G, NULL);
    eq("the object's address is kept", T MAIN OBJECT STORE "  store ptr %o, ptr %q, align 8\n" CALL END G, NULL);
    eq("one of two pointers", T MAIN OBJECT STORE "  %s = select i1 %c, ptr %o, ptr %q\n" CALL END G, NULL);
    eq("a caller with an unknown object", T MAIN OBJECT STORE CALL "  call fastcc void @g(ptr %q)\n" END G, NULL);
    eq("a method whose address is taken", T MAIN OBJECT STORE CALL END G "@table = constant ptr @g\n", NULL);
    eq("a method others can call", T MAIN OBJECT STORE CALL END "define void @g(ptr nonnull %this) {\n  %0 = getelementptr %class.I, ptr %this, i64 0, i32 1\n" LOAD END, NULL);
    eq("another address space", T MAIN OBJECT "  store ptr addrspace(1) %u, ptr %m, align 8\n" CALL END G, NULL);
    eq("another member", T MAIN OBJECT "  %n = getelementptr inbounds %class.I, ptr %o, i64 0, i32 2, i32 1\n  store ptr addrspace(2) %u, ptr %n, align 8\n" CALL END G, NULL);
    eq("empty", "", NULL); eq("null", NULL, NULL);
    printf("%d failed\n", failed); return failed != 0;
}
