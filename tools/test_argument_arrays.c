// cc -O1 -I plugin tools/test_argument_arrays.c -o /tmp/t && /tmp/t
// The metadata of the rewrite. What the shaders read is checked on the card by tools/check_argument_arrays.m.
#include "nvmtl_argument_arrays.h"
static int failed;
#define HEAD "\n%struct.A = type { [40 x ptr addrspace(1)] }\ndefine void @k(ptr addrspace(1) noundef \"a, b\" %r, ptr addrspace(2) %a, i32 %i) #0 {\nentry:\n  %n = zext i32 %i to i64\n"
#define META "  ret void\n}\n\n!air.kernel = !{!0}\n!0 = !{ptr @k, !1, !2}\n!1 = !{}\n!2 = !{!3, !4}\n!3 = !{i32 0, !\"air.buffer\", !\"air.location_index\", i32 0, i32 1}\n"
#define ARG "!4 = !{i32 1, !\"air.indirect_buffer\", !\"air.location_index\", i32 1, i32 1, "
#define INFO "!\"air.struct_type_info\", !5, !\"air.arg_name\", !\"a\"}\n"
#define FIELD(offset, size, count, type, node) "i32 " #offset ", i32 " #size ", i32 " #count ", !\"" type "\", !\"t\", !\"air.indirect_argument\", !" #node
#define NODE(n, at, count, access, type) "!" #n " = !{i32 0, !\"air.texture\", !\"air.location_index\", i32 " #at ", i32 " #count ", !\"air." access "\", !\"air.arg_type_name\", !\"" type "\", !\"air.arg_name\", !\"t\"}\n"
#define T2 "texture2d<float, sample>"
#define NEW(n) ARG "!\"nvmtl.struct_type_info\", !5, !\"air.struct_type_info\", !" #n ", !\"air.arg_name\", !\"a\"}\n"
static void eq(const char *what, const char *in, const char *want) {
    char *g = nvmtl_argument_arrays(in); const int ok = want ? g && !strcmp(g, want) : !g;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { failed++; printf("--- got\n%s\n", g ? g : "(no rewrite)"); }
    free(g);
}
int main(void) {
#define S2 "!5 = !{" FIELD(0, 8, 0, "uint", 9) ", " FIELD(8, 16, 0, "array<" T2 ", 2>", 6) ", " FIELD(24, 8, 0, T2, 7) "}\n"
    eq("a small array between two members", HEAD META ARG INFO S2 NODE(6, 1, 2, "sample", "array<" T2 ", 2>"),
       HEAD META NEW(9) S2 NODE(6, 1, 2, "sample", "array<" T2 ", 2>") NODE(7, 1, 1, "sample", T2) NODE(8, 2, 1, "sample", T2)
       "!9 = !{" FIELD(0, 8, 0, "uint", 9) ", " FIELD(8, 8, 0, T2, 7) ", " FIELD(16, 8, 0, T2, 8) ", " FIELD(24, 8, 0, T2, 7) "}\n");
#define S40 "!5 = !{" FIELD(0, 8, 40, T2, 6) "}\n"
#define READ(name, index) "  %" name ".p = getelementptr inbounds %struct.A, ptr addrspace(2) %a, i64 0, i32 0, i64 " index "\n  %" name " = load ptr addrspace(1), ptr addrspace(2) %" name ".p, align 8\n"
    eq("a large array: the first element and those read", HEAD READ("x", "%n") READ("y", "21") META ARG INFO S40 NODE(6, 0, 40, "sample", T2),
       HEAD READ("x", "%n") READ("y", "21") META NEW(9) S40 NODE(6, 0, 40, "sample", T2) NODE(7, 0, 1, "sample", T2) NODE(8, 21, 1, "sample", T2) "!9 = !{" FIELD(0, 8, 0, T2, 7) ", " FIELD(168, 8, 0, T2, 8) "}\n");
    eq("a large array given to another function", HEAD "  call void @other(ptr addrspace(2) %a)\n" META ARG INFO S40 NODE(6, 0, 40, "sample", T2), NULL);
#define W "texture2d<float, write>"
#define SW "!5 = !{" FIELD(0, 16, 0, "array<" W ", 2>", 6) "}\n"
    eq("writable, constant index", HEAD READ("x", "1") META ARG INFO SW NODE(6, 0, 2, "write", "array<" W ", 2>"),
       HEAD READ("x", "1") META NEW(9) SW NODE(6, 0, 2, "write", "array<" W ", 2>") NODE(7, 0, 1, "write", W) NODE(8, 1, 1, "write", W) "!9 = !{" FIELD(0, 8, 0, W, 7) ", " FIELD(8, 8, 0, W, 8) "}\n");
    eq("writable, run-time index", HEAD READ("x", "%n") META ARG INFO SW NODE(6, 0, 2, "write", "array<" W ", 2>"), NULL);
    eq("writable, a pointer from somewhere else", HEAD "  %q = load ptr addrspace(2), ptr addrspace(1) %r, align 8\n  %z = load ptr addrspace(1), ptr addrspace(2) %q, align 8\n" META ARG INFO SW NODE(6, 0, 2, "write", "array<" W ", 2>"), NULL);
    eq("one texture", HEAD META ARG INFO "!5 = !{" FIELD(0, 8, 0, T2, 6) "}\n" NODE(6, 0, 1, "sample", T2), NULL);
    eq("samplers and numbers", HEAD META ARG INFO "!5 = !{" FIELD(0, 32, 0, "array<sampler, 4>", 6) ", " FIELD(32, 4, 8, "float", 6) "}\n" NODE(6, 0, 4, "sampler", "array<sampler, 4>"), NULL);
    eq("a node that is not there", HEAD META ARG INFO S40, NULL);
    eq("nothing", "", NULL); if (nvmtl_argument_arrays(NULL)) failed++;
#define SIZE "declare i32 @air.get_width_texture_2d(ptr addrspace(1), i32)\n"
    char *g = nvmtl_argument_calls(HEAD META ARG INFO S40 NODE(6, 0, 1, "sample", T2) SIZE); if (!g || !strstr(g, "\n; @air.sample_")) { failed++; puts("FAIL a size alone"); } free(g);
    if (nvmtl_argument_calls(HEAD META ARG INFO S40 NODE(6, 0, 1, "sample", T2) SIZE "declare void @air.read_texture_2d.v4f32()\n")) { failed++; puts("FAIL a size and a read"); }
    if (nvmtl_argument_calls(HEAD META ARG INFO S40 NODE(6, 0, 1, "sample", T2)) || nvmtl_argument_calls(HEAD META SIZE) || nvmtl_argument_calls(NULL)) { failed++; puts("FAIL no texture used"); }
    printf("%d failed\n", failed); return failed != 0;
}
