#pragma once
// An OpenCL kernel arrives as an entry function that hands its parameters to "#internal_main", and that one to the function
// the program wrote. When the written function is a single block, the translator loses the type of a buffer on the way: a
// buffer of uchar4, short2, long2, float8 and the like refused the kernel ("a struct member index must be an OpConstant").
// Metal kernels, whose buffers are parameters of the entry function itself, never had this. So the body of
// "#internal_main" takes the place of the call to it, and then the body of the written function the place of that call.
// The functions stay in the module when something else calls them.
#include "nvmtl_opencl_calls.h"

typedef struct { const nvmtl_oc_arg *from, *to; int n, k; } nvmtl_oc_names;   // k: which of the two bodies
// `l`..`e` with every parameter replaced by what the call passes and every other %name made its own.
static void nvmtl_oc_take(nvmtl_ab_out *o, const char *l, const char *e, const nvmtl_oc_names *m) {
    const char *done = l; int quoted = 0;
    for (const char *p = l; p < e; p++) {
        if (*p == '"') quoted = !quoted;
        if (*p != '%' || quoted) continue;
        const char *z = p + 1; while (z < e && nvmtl_oc_name_char(*z)) z++;
        if (z == p + 1 || nvmtl_oc_starts(p, "%struct.") || nvmtl_oc_starts(p, "%union.") || nvmtl_oc_starts(p, "%opencl.")) continue;   // a type keeps its name
        int i = 0; while (i < m->n && (m->from[i].n != z - p || strncmp(m->from[i].p, p, (size_t)(z - p)))) i++;
        nvmtl_ab_put(o, done, (size_t)(p - done));
        if (i < m->n) nvmtl_ab_put(o, m->to[i].p, (size_t)m->to[i].n); else { nvmtl_ab_f(o, "%%nvmtl.body%d.", m->k); nvmtl_ab_put(o, p + 1, (size_t)(z - p - 1)); }
        done = z; p = z - 1;
    }
    nvmtl_ab_put(o, done, (size_t)(e - done));
}
// The module with one call of the entry function at `f` replaced by the body it calls, or NULL.
static char *nvmtl_oc_body(const char *ll, const char *f, int k) {
    enum { MANY = 96 }; nvmtl_oc_arg to[MANY], from[MANY];
    const char *head = nvmtl_oc_eol(f), *end = strstr(f, "\n}"), *call = NULL, *at; if (!end || head >= end) return NULL;
    int blocks = 0;
    for (const char *l = head + 1; l < end; l = nvmtl_oc_eol(l) + 1) {   // one block: instructions, the call, the return
        if (nvmtl_oc_name_char(*l) || *l == '"') { if (blocks++) return NULL; continue; }
        if (nvmtl_oc_starts(l, "  br ") || nvmtl_oc_starts(l, "  switch ") || nvmtl_oc_starts(l, "  unreachable")) return NULL;
        if (nvmtl_oc_starts(l, "  ret void")) break;
        call = l;
    }
    if (!call) return NULL;
    const char *ce = nvmtl_oc_eol(call); at = nvmtl_oc_find(call, ce, "call ");
    if (!at || nvmtl_oc_find(call, ce, " = ") || !(at = nvmtl_oc_find(at, ce, " void @"))) return NULL;
    at += 6; const char *q = strchr(at, '('); if (!q || q >= ce || nvmtl_oc_starts(at, "@\"#internal_main\"(") != !k || nvmtl_oc_starts(at, "@air.") || nvmtl_oc_starts(at, "@llvm.")) return NULL;
    const char *d = nvmtl_oc_define(ll, at, (size_t)(q - at)), *de = d ? nvmtl_oc_eol(d) : NULL, *stop = d ? strstr(d, "\n}") : NULL; if (!stop || de >= stop || d == f) return NULL;
    const int n = nvmtl_oc_args_max(q, ce, to, MANY), m = nvmtl_oc_args_max(strchr(strchr(d, '@'), '('), de, from, MANY);
    if (!n || n != m) return NULL;
    for (int i = 0; i < m; i++) if (from[i].p[0] != '%') return NULL;
    int labels = 0; for (const char *l = de + 1; l < stop; l = nvmtl_oc_eol(l) + 1) labels += nvmtl_oc_name_char(*l) || *l == '"';
    const int named = nvmtl_oc_name_char(de[1]); if (de[1] == '"' || (labels && !named && nvmtl_oc_find(de, stop, " phi "))) return NULL;
    const nvmtl_oc_names names = { from, to, n, k };
    nvmtl_ab_out o = { 0 }; nvmtl_ab_put(&o, ll, (size_t)(call - ll));
    const char *b = de + 1;
    if (labels > named) nvmtl_ab_f(&o, "  br label %%nvmtl.body%d.%.*s\n", k, named ? (int)strcspn(b, ":") : 5, named ? b : "entry");
    if (labels > named && !named) nvmtl_ab_f(&o, "nvmtl.body%d.entry:\n", k);
    if (labels == named && named) b = nvmtl_oc_eol(b) + 1;   // a single block goes on in the block of the call
    for (const char *y; b < stop; b = y + 1) {
        y = nvmtl_oc_eol(b); if (y > stop) y = stop;
        if (nvmtl_oc_name_char(*b)) nvmtl_ab_f(&o, "nvmtl.body%d.", k);
        nvmtl_oc_take(&o, b, y, &names); nvmtl_ab_put(&o, "\n", 1);
    }
    nvmtl_ab_put(&o, end + 1, strlen(end + 1));   // from the closing brace: the body has a return of its own
    if (o.bad) { free(o.p); return NULL; }
    // The function goes when nothing names it any more.
    char name[200]; const size_t len = (size_t)(q - at); if (len + 2 > sizeof name) return o.p;
    memcpy(name, at, len); name[len] = 0; char *def = (char *)nvmtl_oc_define(o.p, name, len), *last = def ? strstr(def, "\n}\n") : NULL; int uses = 0;
    for (const char *p = o.p; (p = strstr(p, name)); p += len) uses += !nvmtl_oc_name_char(p[len]) && p[len] != '"';
    if (last && uses == 1) memmove(def, last + 3, strlen(last + 3) + 1);
    return o.p;
}
// The rewritten module (malloc'd), or NULL when it has no such kernel.
static char *nvmtl_opencl_body(const char *ll) {
    if (!ll || !strstr(ll, "\ndefine void @__entry_") || !strstr(ll, "@\"#internal_main\"(")) return NULL;
    char *now = NULL; size_t from = 0;
    for (const char *f; (f = strstr((now ? now : ll) + from, "\ndefine void @__entry_"));) {
        const size_t at = (size_t)(f + 1 - (now ? now : ll));
        for (int k = 0; k < 2; k++) { char *next = nvmtl_oc_body(now ? now : ll, (now ? now : ll) + at, k); if (!next) break; free(now); now = next; }
        from = at;
    }
    return now;
}
