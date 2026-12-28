#pragma once
// Three things Apple's OpenCL compiler writes into a kernel that the translator refuses. The kernel is refused as a whole.
//
// async_work_group_copy, async_work_group_strided_copy     the function the kernel calls only hands its parameters on, all
//     but the first, to a second one, gld_air.async_wg_copy..., with a loop shared by the work-items. The buffer's offset
//     and a threadgroup pointer to vectors cannot cross those calls, so the loop is put in the place of the call and both
//     functions go. The loop asks for its place with air.get_local_id.i16 and air.get_local_size.i16, which the
//     translator does not know. The same numbers are among the seven <3 x i32> that every OpenCL function is handed, the
//     third and the fifth (gld_air.get_local_id.i32 and gld_air.get_local_size.i32 take them from there).
//     The event is a threadgroup pointer that is always null and that nothing reads: wait_group_events is a barrier
// mem_fence, read_mem_fence, write_mem_fence     exchange the two flag bits with llvm.bitreverse.i2. The translator
//     reverses 32 bits only, so a narrower value is widened, reversed there and shifted back
// prefetch     a hint. Its llvm.prefetch call is left out
#include "nvmtl_air_builtins.h"

#define NVMTL_OC_ARGS 24
static int nvmtl_oc_starts(const char *p, const char *w) { return !strncmp(p, w, strlen(w)); }
static const char *nvmtl_oc_find(const char *p, const char *e, const char *w) { const char *f = strstr(p, w); return f && f < e ? f : NULL; }
static const char *nvmtl_oc_eol(const char *p) { const char *e = strchr(p, '\n'); return e ? e : p + strlen(p); }
static int nvmtl_oc_name_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '_' || c == '$' || c == '-'; }
// 1 for the function a kernel calls, 2 for the one with the loop. `p` is at the name's "@".
static int nvmtl_oc_kind(const char *p) {
    if (nvmtl_oc_starts(p, "@_Z21async_work_group_copy") || nvmtl_oc_starts(p, "@_Z29async_work_group_strided_copy")) return 1;
    return nvmtl_oc_starts(p, "@gld_air.async_wg_copy.") || nvmtl_oc_starts(p, "@gld_air.async_wg_strided_copy.") ? 2 : 0;
}
static const char *nvmtl_oc_define(const char *ll, const char *name, size_t len) {   // the line that defines `name`
    for (const char *d = ll; (d = strstr(d, "\ndefine ")); d++) {
        const char *a = strchr(d + 1, '@');
        if (a && a < nvmtl_oc_eol(d + 1) && !strncmp(a, name, len) && a[len] == '(') return d + 1;
    }
    return NULL;
}
typedef struct { const char *p; int n; } nvmtl_oc_arg;
// The values between the parenthesis at `p` and its end, without their types. The count, or 0 when one cannot be read.
static int nvmtl_oc_args_max(const char *p, const char *e, nvmtl_oc_arg *a, int max) {
    int depth = 0, n = 0; const char *from = p + 1;
    for (; p < e; p++) {
        if (*p == '(' || *p == '<' || *p == '[' || *p == '{') depth++;
        const int last = *p == ')' && depth == 1;
        if (last || (*p == ',' && depth == 1)) {
            const char *v = nvmtl_oc_find(from, p, " getelementptr "), *t = p;
            if (n == max) return 0;
            if (v) v++; else { while (t > from && t[-1] != ' ') t--; v = t; }
            if (v >= p || v == from) return 0;
            a[n++] = (nvmtl_oc_arg){ v, (int)(p - v) }; from = p + 1;
            if (last) return n;
        }
        if (*p == ')' || *p == '>' || *p == ']' || *p == '}') depth--;
    }
    return 0;
}
static int nvmtl_oc_args(const char *p, const char *e, nvmtl_oc_arg *a) { return nvmtl_oc_args_max(p, e, a, NVMTL_OC_ARGS); }
// `l`..`e` with every %name of the loop's function replaced: a parameter by what the call passes, the rest by a name of its own.
static void nvmtl_oc_rename(nvmtl_ab_out *o, const char *l, const char *e, const nvmtl_oc_arg *a, int n, int k) {
    const char *done = l;
    for (const char *p = l; p < e; p++) {
        if (*p != '%') continue;
        const char *z = p + 1; int number = 1; while (z < e && nvmtl_oc_name_char(*z)) { number &= *z >= '0' && *z <= '9'; z++; }
        const long i = number && z > p + 1 ? strtol(p + 1, NULL, 10) : n;
        nvmtl_ab_put(o, done, (size_t)(p - done));
        if (i < n) nvmtl_ab_put(o, a[i].p, (size_t)a[i].n); else { nvmtl_ab_f(o, "%%nvmtl.async%d.", k); nvmtl_ab_put(o, p + 1, (size_t)(z - p - 1)); }
        done = z; p = z - 1;
    }
    nvmtl_ab_put(o, done, (size_t)(e - done));
}
// The module with the copy called on the line `l`..`e` in the place of the call, or NULL when something is not as expected.
static char *nvmtl_oc_copy(const char *ll, const char *l, const char *e, const char *at, int k) {
    nvmtl_oc_arg a[NVMTL_OC_ARGS], params[NVMTL_OC_ARGS]; const char *q = strchr(at, '('); int id = -1, size = -1, vectors = 0;
    if (!q || q >= e) return NULL;
    const char *d = nvmtl_oc_define(ll, at, (size_t)(q - at)), *end = d ? strstr(d, "\n}") : NULL, *loop = end ? nvmtl_oc_find(d, end, " @gld_air.async_wg_") : NULL, *lq = loop ? strchr(loop, '(') : NULL;
    if (!lq || lq >= end) return NULL;
    const int n = nvmtl_oc_args(q, e, a) - 1, handed = nvmtl_oc_args(lq, nvmtl_oc_eol(lq), params);
    if (n < 11 || handed != n) return NULL;
    for (int i = 0; i < n; i++) { char *z; if (params[i].p[0] != '%' || strtol(params[i].p + 1, &z, 10) != i + 1 || z != params[i].p + params[i].n) return NULL; }
    const char *f = nvmtl_oc_define(ll, loop + 1, (size_t)(lq - loop - 1)), *fe = f ? nvmtl_oc_eol(f) : NULL, *stop = f ? strstr(f, "\n}") : NULL;
    if (!stop || nvmtl_oc_args(f + (lq - loop - 1) + (strchr(f, '@') - f), fe, params) != n || !nvmtl_oc_starts(fe, "\nentry:")) return NULL;
    for (int i = 0; i < n; i++) if (nvmtl_oc_starts(params[i].p - (params[i].p - f > 10 ? 10 : 0), "<3 x i32> ") || nvmtl_oc_starts(params[i].p - (params[i].p - f > 18 ? 18 : 0), "<3 x i32> noundef ")) { vectors++; if (vectors == 3) id = i; if (vectors == 5) size = i; }
    if (vectors != 7) return NULL;
    const nvmtl_oc_arg *v = a + 1;
    // The block the call is in ends at the copy, and what follows the call is a block of its own: the edges that left the
    // first leave the second.
    const char *start = ll; for (const char *s = ll; (s = nvmtl_oc_find(s, l, "\ndefine ")); s++) start = s + 1;
    const char *tail = strstr(e, "\n}"), *head = nvmtl_oc_eol(start); char from[128] = "", to[48]; if (!tail || head >= l) return NULL;
    for (const char *s = head + 1; s < l; s = nvmtl_oc_eol(s) + 1) {
        const char *z = s; while (nvmtl_oc_name_char(*z)) z++;
        if (z > s && *z == ':' && z - s < 120) snprintf(from, sizeof from, ", %%%.*s ]", (int)(z - s), s);
    }
    if (!from[0]) {   // the first block has no label: it has the number after the last parameter
        nvmtl_oc_arg own[NVMTL_OC_ARGS]; const char *sign = strchr(start, '@'), *o = sign ? strchr(sign, '(') : NULL; const int m = o ? nvmtl_oc_args(o, head, own) : 0;
        if (!m || own[m - 1].p[0] != '%') return NULL;
        snprintf(from, sizeof from, ", %%%ld ]", strtol(own[m - 1].p + 1, NULL, 10) + 1);
    }
    snprintf(to, sizeof to, ", %%nvmtl.async%d.done ]", k);
    nvmtl_ab_out o = { 0 }; nvmtl_ab_put(&o, ll, (size_t)(start - ll));
    for (const char *s = start, *z; s < tail; s = z + 1) {
        z = nvmtl_oc_eol(s);
        if (s == l) {
            nvmtl_ab_f(&o, "  br label %%nvmtl.async%d.entry\n", k);
            for (const char *b = fe + 1, *y; b < stop; b = y + 1) {
                y = nvmtl_oc_eol(b); char r[48]; int c, used = 0;
                const char *w = nvmtl_oc_find(b, y, " = call i16 @air.get_local_");
                if (nvmtl_oc_starts(b, "  ret ")) nvmtl_ab_f(&o, "  br label %%nvmtl.async%d.done", k);
                else if (w && sscanf(b, "  %%%47[0-9]", r) == 1 && ((sscanf(w, " = call i16 @air.get_local_id.i16(i16 %d)%n", &c, &used) == 1 && used) || (sscanf(w, " = call i16 @air.get_local_size.i16(i16 %d)%n", &c, &used) == 1 && used)) && c >= 0 && c < 3) {
                    const nvmtl_oc_arg *g = &v[w[27] == 'i' ? id : size];
                    nvmtl_ab_f(&o, "  %%nvmtl.async%d.w%s = extractelement <3 x i32> %.*s, i32 %d\n", k, r, g->n, g->p, c);
                    nvmtl_ab_f(&o, "  %%nvmtl.async%d.%s = trunc i32 %%nvmtl.async%d.w%s to i16", k, r, k, r);
                } else if (w) { free(o.p); return NULL; }
                else { if (nvmtl_oc_name_char(*b)) nvmtl_ab_f(&o, "nvmtl.async%d.", k); nvmtl_oc_rename(&o, b, y, v, n, k); }
                nvmtl_ab_put(&o, "\n", 1);
            }
            nvmtl_ab_f(&o, "nvmtl.async%d.done:\n", k);
            const char *is = nvmtl_oc_find(l, e, " = ");
            if (is) { nvmtl_ab_put(&o, l, (size_t)(is - l)); nvmtl_ab_f(&o, " = bitcast ptr addrspace(3) null to ptr addrspace(3)\n"); }
            continue;
        }
        const char *done = s;
        if (nvmtl_oc_find(s, z, " = phi ")) for (const char *p = s; (p = nvmtl_oc_find(p, z, from)); p = done) { nvmtl_ab_put(&o, done, (size_t)(p - done)); nvmtl_ab_f(&o, "%s", to); done = p + strlen(from); }
        nvmtl_ab_put(&o, done, (size_t)(z + 1 - done));
    }
    nvmtl_ab_put(&o, tail + 1, strlen(tail + 1));
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
// The module with every copy in the place of its call and without the functions they were in. NULL when it has none, or
// when one of them is not as expected: then all stay as they are.
static char *nvmtl_oc_copies(const char *ll) {
    char *now = NULL; int k = 0;
    for (const char *l = ll; *l;) {
        const char *e = nvmtl_oc_eol(l), *at = NULL;
        if (nvmtl_oc_starts(l, "define ")) { const char *a = strchr(l, '@'); if (a && a < e && nvmtl_oc_kind(a)) { l = strstr(l, "\n}"); if (!l) break; l += 2; continue; } }
        else if (nvmtl_oc_starts(l, "  ")) { const char *c = nvmtl_oc_find(l, e, "call "); for (const char *p = c; p && !at && (p = nvmtl_oc_find(p, e, " @")); p++) if (nvmtl_oc_kind(p + 1) == 1) at = p + 1; }
        if (at) {
            const size_t offset = (size_t)(l - (now ? now : ll)); char *next = nvmtl_oc_copy(now ? now : ll, l, e, at, k++);
            free(now); now = next; if (!now) return NULL;
            l = now + offset; continue;   // the first line of the copy
        }
        l = *e ? e + 1 : e;
    }
    if (!now) return NULL;
    nvmtl_ab_out o = { 0 }; const char *done = now;
    for (const char *l = now; *l;) {
        const char *e = nvmtl_oc_eol(l), *a = nvmtl_oc_starts(l, "define ") ? strchr(l, '@') : NULL;
        if (a && a < e && nvmtl_oc_kind(a)) { nvmtl_ab_put(&o, done, (size_t)(l - done)); l = strstr(l, "\n}\n"); if (!l) { free(o.p); free(now); return NULL; } done = l += 3; continue; }
        if (nvmtl_oc_starts(l, "declare i16 @air.get_local_id.i16(") || nvmtl_oc_starts(l, "declare i16 @air.get_local_size.i16(")) { nvmtl_ab_put(&o, done, (size_t)(l - done)); done = *e ? e + 1 : e; }
        l = *e ? e + 1 : e;
    }
    nvmtl_ab_put(&o, done, strlen(done)); free(now);
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
// The module without prefetch and with narrow bit reversals done on 32 bits, or NULL when it has neither.
static char *nvmtl_oc_lines(const char *ll) {
    nvmtl_ab_out o = { 0 }; int reversed = 0; const char *done = ll;
    for (const char *l = ll, *e; *l; l = *e ? e + 1 : e) {
        e = nvmtl_oc_eol(l); char v[48], x[48]; int to = 0, bits = 0, same = 0, end = 0;
        const char *c = nvmtl_oc_find(l, e, "call "), *f = nvmtl_oc_find(l, e, " @llvm.prefetch.p"), *r = c ? nvmtl_oc_find(c, e, "call i") : NULL;
        const int hint = f && (nvmtl_oc_starts(l, "declare ") || (c && c < f && nvmtl_oc_starts(l, "  ")));
        const int rev = !hint && r && r == c && sscanf(l, "  %%%47[^ ] = ", v) == 1 && sscanf(r, "call i%d @llvm.bitreverse.i%d(i%d %47[^) ])%n", &to, &bits, &same, x, &end) == 4 && end && to == bits && same == bits && bits > 1 && bits < 32;
        if (!hint && !rev) continue;
        nvmtl_ab_put(&o, done, (size_t)(l - done)); done = *e ? e + 1 : e;
        if (!rev) continue;
        nvmtl_ab_f(&o, "  %%nvmtl.wide%s = zext i%d %s to i32\n  %%nvmtl.back%s = call i32 @llvm.bitreverse.i32(i32 %%nvmtl.wide%s)\n", v, bits, x, v, v);
        nvmtl_ab_f(&o, "  %%nvmtl.down%s = lshr i32 %%nvmtl.back%s, %d\n  %%%s = trunc i32 %%nvmtl.down%s to i%d\n", v, v, 32 - bits, v, v, bits);
        reversed = 1;
    }
    if (done == ll) return NULL;
    nvmtl_ab_put(&o, done, strlen(done));
    if (reversed && o.p && !strstr(o.p, "declare i32 @llvm.bitreverse.i32(")) {
        nvmtl_ab_out d = { 0 }; char *at = strstr(o.p, "\nattributes #"), *meta = strstr(o.p, "\n!"); if (!at || (meta && meta < at)) at = meta;
        const size_t head = at ? (size_t)(at + 1 - o.p) : o.n;
        nvmtl_ab_put(&d, o.p, head); nvmtl_ab_f(&d, "declare i32 @llvm.bitreverse.i32(i32)\n"); nvmtl_ab_put(&d, o.p + head, o.n - head);
        d.bad |= o.bad; free(o.p); o = d;
    }
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_opencl_calls(const char *ll) {
    if (!ll) return NULL;
    char *copies = strstr(ll, "@gld_air.async_wg_") ? nvmtl_oc_copies(ll) : NULL; const char *now = copies ? copies : ll;
    char *lines = strstr(now, "@llvm.bitreverse.i") || strstr(now, "@llvm.prefetch.p") ? nvmtl_oc_lines(now) : NULL;
    if (!lines) return copies;
    free(copies); return lines;
}
