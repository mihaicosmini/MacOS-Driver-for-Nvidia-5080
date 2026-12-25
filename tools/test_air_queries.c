// cc -O1 -I plugin tools/test_air_queries.c -o /tmp/t && /tmp/t
// The text of the rewrite. The values are checked on the card by tools/check_queries.m.
#include "nvmtl_air_queries.h"
static int failed;
static int count(const char *s, const char *w) { int n = 0; for (; s && (s = strstr(s, w)); s++) n++; return n; }
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
#define CALL "  %1 = call i32 @air.get_array_size_depth_2d_array(ptr addrspace(1) %t) #2\n"
#define META "attributes #0 = { nounwind }\n\n!air.kernel = !{!0}\n"
int main(void) {
    char *g = nvmtl_air_queries("define void @k() {\n" CALL "}\ndeclare i32 @air.get_array_size_depth_2d_array(ptr addrspace(1)) #1\n" META), *a = nvmtl_air_queries(g);
    ok("a depth array", count(g, "%1 = call i32 @air.get_array_size_texture_2d_array(ptr addrspace(1) %t) #2") == 1 && count(g, "declare i32 @air.get_array_size_texture_2d_array(") == 1 && !strstr(g, "_depth_") && !a); free(g);
    g = nvmtl_air_queries("define void @k() {\n" CALL "}\ndeclare i32 @air.get_array_size_depth_2d_array(ptr addrspace(1)) #1\ndeclare i32 @air.get_array_size_texture_2d_array(ptr addrspace(1)) #1\n" META);
    ok("beside a color array: one declaration", count(g, "declare i32 @air.get_array_size_texture_2d_array(") == 1); free(g);
    g = nvmtl_air_queries("define void @k() {\n  %1 = call i1 @air.simd_vote_all.i64(i64 %m)\n}\ndeclare i1 @air.simd_vote_all.i64(i64)\ndeclare i64 @air.simd_ballot.i64(i1)\n" META);
    ok("a vote", count(g, "%1 = call i1 @nvmtl.simd_vote_all.i64(i64 %m)") == 1 && count(g, "define internal i1 @nvmtl.simd_vote_all.i64(") == 1 && count(g, "declare i64 @air.simd_ballot.i64(") == 1); free(g);
    ok("nothing to do", !nvmtl_air_queries("define void @k() {\n}\ndeclare i32 @air.get_array_size_texture_2d_array(ptr addrspace(1))\n" META)); ok("empty", !nvmtl_air_queries("")); ok("null", !nvmtl_air_queries(NULL));
    printf("%d failed\n", failed); return failed != 0;
}
