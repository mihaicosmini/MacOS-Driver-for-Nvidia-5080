#pragma once
// Read-modify-write atomics on 1D, 2D and 3D textures.
//
// The compiler passes an offset after the coordinate (and the layer of an array), always zero because Metal has no way to
// ask for another one:
//     call <4 x i32> @air.atomic_fetch_add_explicit_texture_2d.u.v4i32(ptr addrspace(1) %t, <2 x i32> %p,
//          <2 x i32> zeroinitializer, <4 x i32> %v, i32 0, i32 3)
// The translator expects the value there, finds two lanes instead of four and refuses the shader. The zero offset is
// removed from the calls and the declaration. Loads and stores are read right, and texture buffers have no offset.
#include "nvmtl_air_builtins.h"

// p is after "@air.". The number of the offset operand and the number of operands with it, or 0.
static int nvmtl_ta_parse(const char *p, int *operands) {
    int cas = 0; const char *q;
    if (!strncmp(p, "atomic_fetch_", 13)) q = p + 13;
    else if (!strncmp(p, "atomic_exchange_", 16)) q = p + 16;
    else if (!strncmp(p, "atomic_compare_exchange_weak_", 29)) { q = p + 29; cas = 1; }
    else return 0;
    const char *end = q + strcspn(q, "( \n"), *t = strstr(q, "explicit_texture_");
    if (!t || t >= end || *end != '(') return 0;
    t += 17; if ((*t < '1' || *t > '3') || t[1] != 'd') return 0;
    if (strstr(t, ".i16.") && strstr(t, ".i16.") < end) return 0;   // the translator reads that one with its offset
    const int layer = !strncmp(t + 2, "_array.", 7); if (!layer && t[2] != '.') return 0;
    *operands = 6 + layer + 2 * cas; return 2 + layer;
}
// Operand number `want` of the list that starts after `(`: from its first character to the comma behind it. Counts all.
static int nvmtl_ta_operand(const char *p, int want, const char **from, const char **to) {
    int depth = 0, n = 0; *from = *to = NULL;
    for (const char *start = p; ; p++) {
        if (!*p || *p == '\n') return 0;
        if (*p == '(' || *p == '<' || *p == '[' || *p == '{') depth++;
        else if (*p == ')' && !depth) { if (n == want) { *from = start; *to = p; } return n + 1; }
        else if (*p == ')' || *p == '>' || *p == ']' || *p == '}') depth--;
        else if (*p == ',' && !depth) { if (n == want) { *from = start; *to = p; } n++; start = p + 2; }
    }
}
// The rewritten module (malloc'd), or NULL when nothing needs it or one of them has another offset.
static char *nvmtl_texture_atomics(const char *ll) {
    nvmtl_ab_out o = { 0 }; const char *done = ll; int made = 0;
    if (!ll) return NULL;
    for (const char *p = ll; (p = strstr(p, "@air.atomic_")); p += 12) {
        int operands, at = nvmtl_ta_parse(p + 5, &operands); const char *from, *to;
        if (!at) continue;
        const char *list = strchr(p, '(') + 1, *l = p; while (l > ll && l[-1] != '\n') l--;
        if (nvmtl_ta_operand(list, at, &from, &to) != operands) continue;
        const size_t n = (size_t)(to - from);
        const int zero = (n > 16 && !strncmp(to - 16, " zeroinitializer", 16)) || (n == 5 && !strncmp(from, "i32 0", 5));
        if (strncmp(l, "declare ", 8) && !zero) { free(o.p); return NULL; }
        nvmtl_ab_put(&o, done, (size_t)(from - done)); done = to + 2; made++;
    }
    if (!made) return NULL;
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
