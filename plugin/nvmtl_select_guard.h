#pragma once
// Keeps a pointer the shader did not choose inside its buffer.
//
// `device const uint *p = c ? a : b + k;` arrives as
//     %g = getelementptr inbounds i32, ptr addrspace(1) %b, i64 %k
//     %p = select i1 %c, ptr addrspace(1) %a, ptr addrspace(1) %g
// SPIR-V cannot select between pointers into two buffers, so the translator loads through both and selects the value.
// In Metal the address that lost the select is never read, and shaders rely on it: k is often out of range exactly when
// c is true (`table + (n - 1) * 1024` for n = 0). Read on the GPU it faults the channel and the command buffer is lost.
//
// The rewrite gives the select its own copy of the pointer, whose index is 0 while that pointer is not chosen:
//     %nvmtl.idx.0 = select i1 %c, i64 0, i64 %k
//     %nvmtl.ptr.0 = getelementptr inbounds i32, ptr addrspace(1) %b, i64 %nvmtl.idx.0
//     %p = select i1 %c, ptr addrspace(1) %a, ptr addrspace(1) %nvmtl.ptr.0
// Nothing is removed or renumbered. Only pointers into buffers (an explicit address space) with one run-time index are
// rewritten: a local array has no page to fault on, and a constant index does not depend on the condition.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *p; size_t n; } nvmtl_sg_span;
typedef struct { char *p; size_t n, cap; int bad; } nvmtl_sg_out;

static int nvmtl_sg_name_char(int c) { return isalnum(c) || c == '_' || c == '.' || c == '$' || c == '-'; }
static const char *nvmtl_sg_eol(const char *p) { const char *e = strchr(p, '\n'); return e ? e : p + strlen(p); }
static int nvmtl_sg_lit(const char **p, const char *lit) {
    const size_t n = strlen(lit);
    if (strncmp(*p, lit, n)) return 0;
    *p += n; return 1;
}
static int nvmtl_sg_local(const char **p, nvmtl_sg_span *s) {   // %name
    const char *q = *p;
    if (*q++ != '%') return 0;
    while (nvmtl_sg_name_char((unsigned char)*q)) q++;
    if (q == *p + 1) return 0;
    *s = (nvmtl_sg_span){ *p, (size_t)(q - *p) }; *p = q; return 1;
}
static int nvmtl_sg_buffer(const char **p) {                    // `ptr addrspace(N) `
    const char *q = *p;
    if (!nvmtl_sg_lit(&q, "ptr addrspace(") || !isdigit((unsigned char)*q)) return 0;
    while (isdigit((unsigned char)*q)) q++;
    if (!nvmtl_sg_lit(&q, ") ")) return 0;
    *p = q; return 1;
}
static void nvmtl_sg_put(nvmtl_sg_out *o, const char *p, size_t n) {
    if (o->bad) return;
    if (o->n + n + 1 > o->cap) {
        const size_t cap = (o->n + n + 1) * 2; char *b = realloc(o->p, cap);
        if (!b) { o->bad = 1; return; }
        o->p = b; o->cap = cap;
    }
    memcpy(o->p + o->n, p, n); o->n += n; o->p[o->n] = 0;
}
static void nvmtl_sg_puts(nvmtl_sg_out *o, const char *s) { nvmtl_sg_put(o, s, strlen(s)); }
// The line that defines `s` in the function text before `at`: past "  %name = ", or NULL.
static const char *nvmtl_sg_definition(const char *fn, const char *at, nvmtl_sg_span s) {
    for (const char *e = at; e > fn; ) {
        const char *l = e - 1;                                   // the newline that ends the line above
        while (l > fn && l[-1] != '\n') l--;
        if ((size_t)(e - l) > s.n + 5 && l[0] == ' ' && l[1] == ' ' && !memcmp(l + 2, s.p, s.n) &&
            !memcmp(l + 2 + s.n, " = ", 3)) return l + 5 + s.n;
        e = l;
    }
    return NULL;
}
// `getelementptr ... T, ptr addrspace(N) %b, i64 %k`, whole line. `head` is everything up to %k.
static int nvmtl_sg_indexed(const char *d, nvmtl_sg_span *head, nvmtl_sg_span *index) {
    const char *e = nvmtl_sg_eol(d), *p = d; nvmtl_sg_span base;
    if (!nvmtl_sg_lit(&p, "getelementptr ")) return 0;
    const char *q = strstr(p, ", ptr addrspace(");
    if (!q || q >= e) return 0;
    q += 2;
    if (!nvmtl_sg_buffer(&q) || !nvmtl_sg_local(&q, &base) || !nvmtl_sg_lit(&q, ", i64 ")) return 0;
    *head = (nvmtl_sg_span){ d, (size_t)(q - d) };
    return nvmtl_sg_local(&q, index) && q == e;
}

// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_select_guard(const char *ll) {
    static const char SEL[] = " = select i1 ";
    if (!ll || strstr(ll, "%nvmtl.idx.")) return NULL;
    nvmtl_sg_out o = { 0 }; const char *done = ll, *fn = ll; unsigned made = 0;
    for (const char *s = ll; (s = strstr(s, SEL)); s++) {
        const char *l = s; while (l > ll && l[-1] != '\n') l--;
        const char *p = s + sizeof SEL - 1; nvmtl_sg_span c, arm[2];
        if (strncmp(l, "  %", 3) || !nvmtl_sg_local(&p, &c) || !nvmtl_sg_lit(&p, ", ") || !nvmtl_sg_buffer(&p) ||
            !nvmtl_sg_local(&p, &arm[0]) || !nvmtl_sg_lit(&p, ", ") || !nvmtl_sg_buffer(&p) || !nvmtl_sg_local(&p, &arm[1])) continue;
        for (const char *n = fn; (n = strstr(n, "\ndefine ")) && n < l; ) fn = ++n;
        unsigned id[2]; int have[2] = { 0, 0 };
        for (int k = 0; k < 2; k++) {
            nvmtl_sg_span head, index; const char *d = nvmtl_sg_definition(fn, l, arm[k]);
            if (!d || !nvmtl_sg_indexed(d, &head, &index)) continue;
            char t[64];
            nvmtl_sg_put(&o, done, (size_t)(l - done)); done = l;
            id[k] = made++; have[k] = 1;
            snprintf(t, sizeof t, "  %%nvmtl.idx.%u = select i1 ", id[k]); nvmtl_sg_puts(&o, t);
            nvmtl_sg_put(&o, c.p, c.n);
            nvmtl_sg_puts(&o, k ? ", i64 0, i64 " : ", i64 "); nvmtl_sg_put(&o, index.p, index.n);
            nvmtl_sg_puts(&o, k ? "\n" : ", i64 0\n");
            snprintf(t, sizeof t, "  %%nvmtl.ptr.%u = ", id[k]); nvmtl_sg_puts(&o, t);
            nvmtl_sg_put(&o, head.p, head.n);
            snprintf(t, sizeof t, "%%nvmtl.idx.%u\n", id[k]); nvmtl_sg_puts(&o, t);
        }
        for (int k = 0; k < 2; k++) {
            if (!have[k]) continue;
            char t[32]; snprintf(t, sizeof t, "%%nvmtl.ptr.%u", id[k]);
            nvmtl_sg_put(&o, done, (size_t)(arm[k].p - done)); nvmtl_sg_puts(&o, t); done = arm[k].p + arm[k].n;
        }
    }
    if (!made) return NULL;
    nvmtl_sg_puts(&o, done);
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
