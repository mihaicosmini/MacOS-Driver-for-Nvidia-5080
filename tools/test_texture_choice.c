// cc -O1 -I plugin tools/test_texture_choice.c -o /tmp/t && /tmp/t
// The text of the rewrite. What the shaders read is checked on the card by tools/check_texture_choice.m.
#include "nvmtl_texture_choice.h"
static int failed;
#define HEAD "\ndefine void @k(ptr addrspace(1) %a, ptr addrspace(1) %b, ptr addrspace(1) %c, i1 %p, i1 %q) #0 {\nentry:\n  br i1 %p, label %x, label %y\n\nx:\n"
#define MIX "  %s = select i1 %q, ptr addrspace(1) %b, ptr addrspace(1) %c\n  br label %y\n\ny:\n  %t = phi ptr addrspace(1) [ %a, %entry ], [ %s, %x ]\n"
#define MIXED "  %nvmtl.tc.s = select i1 %q, i32 1, i32 2\n  br label %y\n\ny:\n  %nvmtl.tc.t = phi i32 [ 0, %entry ], [ %nvmtl.tc.s, %x ]\n"
#define TAIL "  ret void\n}\n!1 = !{!\"air.texture\"}\n"
#define SAMPLE(name, t) "  " name " = tail call { <4 x half>, i8 } @air.sample_texture_2d.v4f16(ptr addrspace(1) readonly " t ", i32 0) #4\n"
#define NUMBERS(s) "  %nvmtl.tu" s ".c1 = icmp eq i32 %nvmtl.tc.t, 1\n  %nvmtl.tu" s ".c2 = icmp eq i32 %nvmtl.tc.t, 2\n"
#define EX(name, r, j) "  " name " = extractvalue { <4 x half>, i8 } " r ", " j "\n"
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_texture_choice(in); const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    free(g);
}
int main(void) {
    eq("a branch and a condition", HEAD MIX SAMPLE("%r", "%t") EX("%v", "%r", "0") TAIL,
       HEAD MIXED NUMBERS("1") SAMPLE("%nvmtl.tu1.0", "%a") SAMPLE("%nvmtl.tu1.1", "%b") SAMPLE("%nvmtl.tu1.2", "%c") EX("%nvmtl.tu2.0", "%nvmtl.tu1.0", "0") EX("%nvmtl.tu2.1", "%nvmtl.tu1.1", "0") EX("%nvmtl.tu2.2", "%nvmtl.tu1.2", "0")
       "  %nvmtl.tu2.s1 = select i1 %nvmtl.tu1.c1, <4 x half> %nvmtl.tu2.1, <4 x half> %nvmtl.tu2.0\n  %v = select i1 %nvmtl.tu1.c2, <4 x half> %nvmtl.tu2.2, <4 x half> %nvmtl.tu2.s1\n" TAIL);
#define SIZE(name, t) "  " name " = call i32 @air.get_width_texture_2d(ptr addrspace(1) " t ", i32 0)\n"
    eq("a plain result", HEAD MIX SIZE("%w", "%t") TAIL, HEAD MIXED NUMBERS("1") SIZE("%nvmtl.tu1.0", "%a") SIZE("%nvmtl.tu1.1", "%b") SIZE("%nvmtl.tu1.2", "%c")
       "  %nvmtl.tu1.s1 = select i1 %nvmtl.tu1.c1, i32 %nvmtl.tu1.1, i32 %nvmtl.tu1.0\n  %w = select i1 %nvmtl.tu1.c2, i32 %nvmtl.tu1.2, i32 %nvmtl.tu1.s1\n" TAIL);
    eq("one select", HEAD "  %s = select i1 %q, ptr addrspace(1) %b, ptr addrspace(1) %c\n" SIZE("%w", "%s") TAIL, NULL);
    eq("a write", HEAD MIX "  call void @air.write_texture_2d.v4f32(ptr addrspace(1) %t, i32 0)\n" TAIL, NULL);
    eq("a buffer", HEAD MIX "  %w = load i32, ptr addrspace(1) %t, align 4\n" TAIL, NULL);
    eq("a texture from memory", HEAD "  %m = load ptr addrspace(1), ptr addrspace(1) %b, align 8\n  %s = select i1 %q, ptr addrspace(1) %m, ptr addrspace(1) %c\n  br label %y\n\ny:\n  %t = phi ptr addrspace(1) [ %a, %entry ], [ %s, %x ]\n" SIZE("%w", "%t") TAIL, NULL);
    eq("null", HEAD "  %s = select i1 %q, ptr addrspace(1) null, ptr addrspace(1) %c\n  br label %y\n\ny:\n  %t = phi ptr addrspace(1) [ %a, %entry ], [ %s, %x ]\n" SIZE("%w", "%t") TAIL, NULL);
    eq("the result used whole", HEAD MIX SAMPLE("%r", "%t") "  store { <4 x half>, i8 } %r, ptr %z, align 8\n" TAIL, NULL);
    eq("no texture in the module", HEAD MIX SIZE("%w", "%t") "  ret void\n}\n", NULL);
    eq("nothing", "", NULL); if (nvmtl_texture_choice(NULL)) failed++;
    printf("%d failed\n", failed); return failed != 0;
}
