// cc -O1 -I plugin tools/test_texture_atomics.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_texture_atomics.m.
#include "nvmtl_texture_atomics.h"
static int failed;
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_texture_atomics(in); const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    if (g) { char *again = nvmtl_texture_atomics(g); if (again) { printf("FAIL %s: rewritten twice\n", what); failed++; free(again); } }
    free(g);
}
#define P "(ptr addrspace(1) captures(none) %t, "
#define D "(ptr addrspace(1) captures(none), "
#define ADD "  %1 = tail call <4 x i32> @air.atomic_fetch_add_explicit_texture_2d.u.v4i32"
#define DADD "declare <4 x i32> @air.atomic_fetch_add_explicit_texture_2d.u.v4i32"
int main(void) {
    eq("2d", ADD P "<2 x i32> zeroinitializer, <2 x i32> zeroinitializer, <4 x i32> splat (i32 1), i32 0, i32 3) #2\n" DADD D "<2 x i32>, <2 x i32>, <4 x i32>, i32, i32) #1\n",
       ADD P "<2 x i32> zeroinitializer, <4 x i32> splat (i32 1), i32 0, i32 3) #2\n" DADD D "<2 x i32>, <4 x i32>, i32, i32) #1\n");
    eq("two calls", ADD P "<2 x i32> %p, <2 x i32> zeroinitializer, <4 x i32> <i32 1, i32 0, i32 0, i32 0>, i32 0, i32 3)\n" ADD P "<2 x i32> <i32 1, i32 2>, <2 x i32> zeroinitializer, <4 x i32> %v, i32 0, i32 3)\n",
       ADD P "<2 x i32> %p, <4 x i32> <i32 1, i32 0, i32 0, i32 0>, i32 0, i32 3)\n" ADD P "<2 x i32> <i32 1, i32 2>, <4 x i32> %v, i32 0, i32 3)\n");
#define A "  %1 = call <4 x i32> @air.atomic_exchange_explicit_texture_2d_array.s.v4i32"
    eq("the offset of an array comes after the layer", A P "<2 x i32> %p, i32 0, <2 x i32> zeroinitializer, <4 x i32> %v, i32 0, i32 3)\n", A P "<2 x i32> %p, i32 0, <4 x i32> %v, i32 0, i32 3)\n");
#define C "  %1 = call i1 @air.atomic_compare_exchange_weak_explicit_texture_3d.u.v4i32"
    eq("compare-exchange", C P "<3 x i32> %p, <3 x i32> zeroinitializer, ptr nonnull %e, <4 x i32> %v, i32 0, i32 0, i32 3)\n", C P "<3 x i32> %p, ptr nonnull %e, <4 x i32> %v, i32 0, i32 0, i32 3)\n");
#define O "  %1 = call <4 x i32> @air.atomic_fetch_or_explicit_texture_1d.u.v4i32"
    eq("1d", O P "i32 0, i32 0, <4 x i32> %v, i32 0, i32 3)\n", O P "i32 0, <4 x i32> %v, i32 0, i32 3)\n");
    eq("another offset is left alone", ADD P "<2 x i32> %p, <2 x i32> %o, <4 x i32> %v, i32 0, i32 3)\n", NULL);
    eq("a load", "  %1 = call <4 x i32> @air.atomic_load_explicit_texture_2d.u.v4i32" P "<2 x i32> %p, <2 x i32> zeroinitializer, i32 0, i32 3)\n", NULL);
    eq("a store", "  call void @air.atomic_store_explicit_texture_2d.u.v4i32" P "<4 x i32> %v, <2 x i32> %p, <2 x i32> zeroinitializer, i32 0, i32 3)\n", NULL);
    eq("a texture buffer", "  %1 = call <4 x i32> @air.atomic_fetch_add_explicit_texture_buffer_1d.u.v4i32" P "i32 %p, <4 x i32> %v, i32 0, i32 3)\n", NULL);
    eq("a buffer atomic", "  %1 = call i32 @air.atomic.global.add.u.i32(ptr addrspace(1) %p, i32 1, i32 0, i32 2, i1 true)\n", NULL);
    eq("cut off", ADD P "<2 x i32> %p", NULL); eq("empty", "", NULL); eq("null", NULL, NULL);
    printf("%d failed\n", failed); return failed != 0;
}
