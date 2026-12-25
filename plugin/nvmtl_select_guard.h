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
// The getelementptr lines of one function, by name. Filled once per function that has a select of pointers, so a module
// is read a fixed number of times however many selects it has.
typedef struct { nvmtl_sg_span name; const char *def; } nvmtl_sg_entry;
typedef struct { nvmtl_sg_entry *slot; size_t cap, used; const char *fn; } nvmtl_sg_table;
static size_t nvmtl_sg_hash(nvmtl_sg_span s) { size_t h = 1469598103u; while (s.n--) h = (h ^ (unsigned char)*s.p++) * 1099511627776003u; return h ^ h >> 29; }
static nvmtl_sg_entry *nvmtl_sg_slot(const nvmtl_sg_table *t, nvmtl_sg_span s) {
    size_t i = nvmtl_sg_hash(s) & (t->cap - 1);
    while (t->slot[i].def && (t->slot[i].name.n != s.n || memcmp(t->slot[i].name.p, s.p, s.n))) i = (i + 1) & (t->cap - 1);
    return &t->slot[i];
}
static int nvmtl_sg_fill(nvmtl_sg_table *t, const char *fn) {
    if (t->fn == fn) return 1;
    if (t->cap) memset(t->slot, 0, t->cap * sizeof *t->slot);
    t->used = 0; t->fn = fn;
    for (const char *l = fn; *l && *l != '}'; ) {
        const char *e = nvmtl_sg_eol(l), *p = l; nvmtl_sg_span name;
        if (nvmtl_sg_lit(&p, "  ") && nvmtl_sg_local(&p, &name) && nvmtl_sg_lit(&p, " = ") && !strncmp(p, "getelementptr ", 14)) {
            if (t->used * 2 >= t->cap) {
                const nvmtl_sg_table old = *t;
                t->cap = old.cap ? old.cap * 2 : 1024;
                if (!(t->slot = calloc(t->cap, sizeof *t->slot))) { free(old.slot); *t = (nvmtl_sg_table){ 0 }; return 0; }
                for (size_t i = 0; i < old.cap; i++) if (old.slot[i].def) *nvmtl_sg_slot(t, old.slot[i].name) = old.slot[i];
                free(old.slot);
            }
            *nvmtl_sg_slot(t, name) = (nvmtl_sg_entry){ name, p }; t->used++;
        }
        l = *e ? e + 1 : e;
    }
    return 1;
}
// The definition of `s` above `at` in the same function: past "  %name = ", or NULL.
static const char *nvmtl_sg_definition(const nvmtl_sg_table *t, const char *at, nvmtl_sg_span s) {
    const char *d = t->cap ? nvmtl_sg_slot(t, s)->def : NULL;
    return d && d < at ? d : NULL;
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
    nvmtl_sg_out o = { 0 }; nvmtl_sg_table defs = { 0 }; const char *done = ll, *fn = ll, *look = ll; unsigned made = 0;
    for (const char *s = ll; (s = strstr(s, SEL)); s++) {
        const char *l = s; while (l > ll && l[-1] != '\n') l--;
        const char *p = s + sizeof SEL - 1; nvmtl_sg_span c, arm[2];
        if (strncmp(l, "  %", 3) || !nvmtl_sg_local(&p, &c) || !nvmtl_sg_lit(&p, ", ") || !nvmtl_sg_buffer(&p) ||
            !nvmtl_sg_local(&p, &arm[0]) || !nvmtl_sg_lit(&p, ", ") || !nvmtl_sg_buffer(&p) || !nvmtl_sg_local(&p, &arm[1])) continue;
        for (; look < l; look = *look ? nvmtl_sg_eol(look) + (*nvmtl_sg_eol(look) != 0) : l) if (!strncmp(look, "define ", 7)) fn = look;
        if (!nvmtl_sg_fill(&defs, fn)) { free(o.p); return NULL; }
        unsigned id[2]; int have[2] = { 0, 0 };
        for (int k = 0; k < 2; k++) {
            nvmtl_sg_span head, index; const char *d = nvmtl_sg_definition(&defs, l, arm[k]);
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
    free(defs.slot);
    if (!made) { free(o.p); return NULL; }
    nvmtl_sg_puts(&o, done);
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
