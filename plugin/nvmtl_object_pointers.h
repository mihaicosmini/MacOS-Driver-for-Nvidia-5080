#pragma once
// Buffer pointers kept in an object. Blender's shaders, and any C++ class in Metal, are written this way:
//     %i = alloca %class.Impl                                        ; { ..., ptr addrspace(2), ... }
//     store ptr addrspace(2) %ub, ptr %member                        ; a getelementptr into %i
//     call fastcc void @main(ptr %i)
// and the method loads the pointer again from `this`. Outside kernels the translator finds the buffer behind such a load but
// loses the way it is indexed: `u[i]` read element 0 for every i, and a structure with a float2 beside a nested structure of
// float4 was refused ("owned Load violates its pointer-pointee and value-type contract"), which is Blender's outline shader.
// The same pointer as an argument of the method is translated correctly, so here the method is handed it.
// A member qualifies when nothing but one store, in the first block of the function that owns the object and ahead of the
// call, can write it: not a method, not a copy of the object, not a use this does not know. All callers must qualify.
#include "nvmtl_texture_tables.h"
#define NVMTL_OP_PATH 48

typedef struct { char name[200], path[NVMTL_OP_PATH]; int fn, type, argument, object, exact; } nvmtl_op_pointer;   // argument: its number, or -1; object: owned here
typedef struct { char path[NVMTL_OP_PATH], value[200]; int object, stores, space; const char *at; } nvmtl_op_fill;
typedef struct { char path[NVMTL_OP_PATH]; int type; } nvmtl_op_block;
typedef struct { char path[NVMTL_OP_PATH]; int fn, argument, type, space, good; } nvmtl_op_need;      // a member a function wants from an argument
typedef struct { const char *l, *open; int from, to; } nvmtl_op_call;
typedef struct { char name[200]; int fn, need; } nvmtl_op_loaded;
typedef struct {
    nvmtl_tt_module m; const char *type[256]; int types, bad, objects;
    nvmtl_op_pointer *p; int np, cp; nvmtl_op_fill *f; int nf, cf; nvmtl_op_block *b; int nb, cb; nvmtl_op_need *n; int nn, cn; nvmtl_op_call *c; int nc, cc; nvmtl_op_loaded *ld; int nl, cl;
} nvmtl_op_state;

static void *nvmtl_op_room(nvmtl_op_state *s, void *list, int n, int *cap, size_t size) {   // list with room for one more
    if (n < *cap) return list;
    void *g = realloc(list, (size_t)(*cap * 2 + 32) * size); if (!g) { s->bad = 1; return list; }
    *cap = *cap * 2 + 32; return g;
}
#define NVMTL_OP_ADD(s, list, n, cap, ...) do { (s)->list = nvmtl_op_room(s, (s)->list, (s)->n, &(s)->cap, sizeof *(s)->list); if (!(s)->bad) (s)->list[(s)->n++] = __VA_ARGS__; } while (0)

static int nvmtl_op_type(nvmtl_op_state *s, const char *t) {
    const size_t n = (size_t)(nvmtl_tt_behind(t) - t);
    for (int i = 0; i < s->types; i++) if ((size_t)(nvmtl_tt_behind(s->type[i]) - s->type[i]) == n && !memcmp(s->type[i], t, n)) return i;
    if (s->types == 256) { s->bad = 1; return 0; }
    s->type[s->types] = t; return s->types++;
}
static nvmtl_op_pointer *nvmtl_op_find(nvmtl_op_state *s, int fn, const char *name) {
    for (int i = 0; i < s->np; i++) if (s->p[i].fn == fn && !strcmp(s->p[i].name, name)) return &s->p[i];
    return NULL;
}
static int nvmtl_op_root(const nvmtl_op_pointer *p) { return p->exact && !*p->path; }
static int nvmtl_op_overlap(const char *a, const char *b) {   // one is the other, or lies in it
    const size_t x = strlen(a), y = strlen(b), n = x < y ? x : y;
    return !strncmp(a, b, n) && (x == y || (x > y ? a : b)[n] == '.');
}
static void nvmtl_op_forbid(nvmtl_op_state *s, int type, const char *path) {
    nvmtl_op_block b = { .type = type }; strlcpy(b.path, path, sizeof b.path); NVMTL_OP_ADD(s, b, nb, cb, b);
}
static int nvmtl_op_forbidden(nvmtl_op_state *s, int type, const char *path) {
    for (int i = 0; i < s->nb; i++) if (s->b[i].type == type && nvmtl_op_overlap(s->b[i].path, path)) return 1;
    return 0;
}
// p moved by the getelementptr at g (behind "getelementptr "). What cannot be followed stays at the part known so far.
static void nvmtl_op_step(nvmtl_op_state *s, const char *g, const char *eol, nvmtl_op_pointer *p) {
    if (!strncmp(g, "inbounds ", 9)) g += 9;
    const char *i = nvmtl_tt_behind(g), *t = s->type[p->type]; const size_t n = (size_t)(nvmtl_tt_behind(t) - t);
    if (!nvmtl_op_root(p) || (size_t)(i - g) != n || memcmp(g, t, n)) { p->exact = 0; return; }
    int first = 1;
    for (i = strchr(i + 2, ','); i && i < eol && !strncmp(i, ", i", 3); first = 0) {
        char *e; const char *v = strchr(i + 2, ' ') + 1; const long k = strtol(v, &e, 10);
        const size_t used = strlen(p->path);
        if (e == v || k < 0 || (first && k) || used + 12 > sizeof p->path) { p->exact = 0; return; }
        if (!first) snprintf(p->path + used, sizeof p->path - used, ".%ld", k);
        i = e;
    }
}
static int nvmtl_op_byval(const char *a, const char *e) { const char *b = strstr(a, "byval("); return b && b < e; }
static int nvmtl_op_argument(const char *define, int k, char *name) {   // the name of argument k
    const char *eol = define + strcspn(define, "\n"), *a = strchr(strstr(define, " @"), '(') + 1;
    for (int i = 0; *a != ')'; i++) {
        const char *e = nvmtl_tt_argument_end(a, eol); if (!e) return 0;
        if (i == k) return !strncmp(a, "ptr ", 4) && strncmp(a, "ptr addrspace(", 14) && !nvmtl_op_byval(a, e) ? nvmtl_tt_last_name(a, e, name) && strlen(name) < 200 : 0;
        a = e; if (*a == ',') a += 2;
    }
    return 0;
}
static int nvmtl_op_internal(const nvmtl_tt_function *f) { const char *in = strstr(f->define, " internal "); return in && in < f->define + strcspn(f->define, "\n"); }
static int nvmtl_op_is(const char *l, const char *at, const char *word) { const size_t n = strlen(word); return (size_t)(at - l) >= n && !memcmp(at - n, word, n); }

// Pointers into objects, through every function they are handed to.
static void nvmtl_op_follow(nvmtl_op_state *s) {
    char name[256], from[256];
    for (int more = 1; more && !s->bad; ) {
        more = 0;
        for (int fn = 0; fn < s->m.nf; fn++) for (const char *l = strchr(s->m.f[fn].define, '\n') + 1, *next; l < s->m.f[fn].stop && !s->bad; l = next) {
            const char *eol = l + strcspn(l, "\n"), *p, *d; next = eol + 1;
            if (strncmp(l, "  %", 3) || !(p = nvmtl_sa_name(l + 2, name, 200)) || strncmp(p, " = ", 3)) continue;
            d = p + 3; nvmtl_op_pointer v = { .argument = -1, .object = -1 }, *w;
            if (!strncmp(d, "alloca %", 8)) { if (nvmtl_op_find(s, fn, name)) continue; v.type = nvmtl_op_type(s, d + 7); v.object = s->objects++; v.exact = 1; }
            else if (!strncmp(d, "bitcast ptr %", 13) || !strncmp(d, "getelementptr ", 14)) {
                const int step = *d == 'g'; p = step ? strstr(d, ", ptr %") : d + 6;
                if (!p || p > eol || !nvmtl_sa_name(p + 6, from, 200) || !(w = nvmtl_op_find(s, fn, from)) || nvmtl_op_find(s, fn, name)) continue;
                v = *w; if (step) nvmtl_op_step(s, d + 14, eol, &v);
            } else continue;
            v.fn = fn; strlcpy(v.name, name, sizeof v.name); NVMTL_OP_ADD(s, p, np, cp, v); more = 1;
        }
        for (int c = 0; c < s->nc && !s->bad; c++) {
            const char *a = s->c[c].open + 1, *eol = a + strcspn(a, "\n");
            for (int k = 0; *a != ')'; k++) {
                const char *e = nvmtl_tt_argument_end(a, eol); if (!e) { s->bad = 1; return; }
                nvmtl_op_pointer *v = nvmtl_tt_last_name(a, e, name) ? nvmtl_op_find(s, s->c[c].from, name) : NULL;
                if (v && nvmtl_op_root(v) && nvmtl_op_argument(s->m.f[s->c[c].to].define, k, from) && !nvmtl_op_find(s, s->c[c].to, from)) {
                    nvmtl_op_pointer w = { .fn = s->c[c].to, .type = v->type, .argument = k, .object = -1, .exact = 1 };
                    strlcpy(w.name, from, sizeof w.name); NVMTL_OP_ADD(s, p, np, cp, w); more = 1;
                }
                a = e; if (*a == ',') a += 2;
            }
        }
    }
}
static void nvmtl_op_want(nvmtl_op_state *s, int fn, int argument, int type, const char *path, int space, int *more) {
    for (int i = 0; i < s->nn; i++) if (s->n[i].fn == fn && s->n[i].argument == argument && !strcmp(s->n[i].path, path)) { if (s->n[i].space != space) nvmtl_op_forbid(s, type, path); return; }
    nvmtl_op_need n = { .fn = fn, .argument = argument, .type = type, .space = space, .good = 1 }; strlcpy(n.path, path, sizeof n.path);
    NVMTL_OP_ADD(s, n, nn, cn, n); *more = 1;
}
// `  %x = load ptr addrspace(N), ptr %p` with p a member of an argument: that pointer, and N.
static nvmtl_op_pointer *nvmtl_op_load(nvmtl_op_state *s, int fn, const char *l, const char *eol, int *space) {
    char name[256]; const char *d = strstr(l, " = load ptr addrspace("); if (!d || d > eol || strncmp(l, "  %", 3)) return NULL;
    d += 22; if ((*d != '1' && *d != '2') || strncmp(d + 1, "), ptr %", 8) || !nvmtl_sa_name(d + 8, name, 200)) return NULL;
    nvmtl_op_pointer *p = nvmtl_op_find(s, fn, name); *space = *d - '0';
    return p && p->argument >= 0 && p->exact && *p->path ? p : NULL;
}
// What every line does with them.
static void nvmtl_op_uses(nvmtl_op_state *s) {
    char name[256];
    for (int fn = 0; fn < s->m.nf; fn++) {
        int entry = 1, k = 0, more = 0;
        for (const char *l = strchr(s->m.f[fn].define, '\n') + 1, *next; l < s->m.f[fn].stop && !s->bad; l = next) {
            const char *eol = l + strcspn(l, "\n"), *at, *b = l; next = eol + 1;
            if (!strncmp(l, "  br ", 5) || !strncmp(l, "  switch ", 9)) entry = 0;
            nvmtl_op_pointer *r = nvmtl_op_load(s, fn, l, eol, &k); if (r) nvmtl_op_want(s, fn, r->argument, r->type, r->path, k, &more);
            const int store = !strncmp(l, "  store ", 8) && strncmp(l + 8, "atomic", 6) && strncmp(l + 8, "volatile", 8);
            while ((b = nvmtl_tt_token(b, eol, name, &at))) {
                nvmtl_op_pointer *p = nvmtl_op_find(s, fn, name); if (!p || at == l + 2) continue;
                if (nvmtl_op_is(l, at, ", ptr ")) {
                    const char *x = strstr(l, " = load "); if (x && x < at) continue;
                    if (store && p->exact && p->object >= 0 && *p->path && !strncmp(l + 8, "ptr addrspace(", 14)) {
                        nvmtl_op_fill f = { .object = p->object, .stores = 1, .space = l[22] - '0', .at = l }, *g = NULL; const char *v = strchr(l, ')') + 2;
                        if (!entry || nvmtl_sa_name(v, f.value, sizeof f.value) != at - 6) f.stores = 2;
                        strlcpy(f.path, p->path, sizeof f.path);
                        for (int i = 0; i < s->nf; i++) if (s->f[i].object == f.object && !strcmp(s->f[i].path, f.path)) g = &s->f[i];
                        if (g) g->stores = 2; else NVMTL_OP_ADD(s, f, nf, cf, f);
                        continue;
                    }
                }
                const char *q = strncmp(l, "  %", 3) ? NULL : nvmtl_sa_name(l + 2, name, sizeof name);
                if (q && nvmtl_op_find(s, fn, name) && (!strncmp(q, " = getelementptr ", 17) || !strncmp(q, " = bitcast ", 11))) continue;
                if ((q = strstr(l, "@llvm.lifetime.")) && q < at) continue;
                const char *open; nvmtl_tt_function *g = nvmtl_tt_callee(&s->m, l, eol, &open);
                if (g && at > open && nvmtl_op_root(p)) {   // handed on whole: followed there, as long as it is the same type
                    int n = 0; const char *a = open + 1, *e;
                    while ((e = nvmtl_tt_argument_end(a, eol)) && e < at) { a = e + 2; n++; }
                    nvmtl_op_pointer *w = e && nvmtl_op_argument(g->define, n, name) ? nvmtl_op_find(s, (int)(g - s->m.f), name) : NULL;
                    if (w && w->argument == n && w->type == p->type) continue;
                }
                nvmtl_op_forbid(s, p->type, p->path);   // anything may happen to it there
            }
        }
    }
}
// Whether `value` of function f is a buffer: an argument the module's metadata calls one, or a place in one. A texture has
// the same type; the translator finds those behind an object already, and refuses some of them as arguments.
static int nvmtl_op_buffer(nvmtl_op_state *s, const nvmtl_tt_function *f, const char *value) {
    char name[256], want[64]; const char *eol = f->define + strcspn(f->define, "\n"), *a = strchr(strstr(f->define, " @"), '(') + 1;
    for (int k = 0; *a != ')'; k++) {
        const char *e = nvmtl_tt_argument_end(a, eol); if (!e) return 0;
        if (nvmtl_tt_last_name(a, e, name) && !strcmp(name, value)) {
            if (nvmtl_op_internal(f)) return 0;
            snprintf(want, sizeof want, "!{i32 %d, !\"air.buffer\"", k); if (strstr(s->m.ll, want)) return 1;
            snprintf(want, sizeof want, "!{i32 %d, !\"air.indirect_buffer\"", k); return strstr(s->m.ll, want) != NULL;
        }
        a = e; if (*a == ',') a += 2;
    }
    const char *d = nvmtl_sa_def(f->define, f->stop, value); return d && !strncmp(d, "getelementptr ", 14);
}
// The pointer call c hands over for member n of its argument, or NULL. In the caller it is a need of its own or the one store.
static const char *nvmtl_op_value(nvmtl_op_state *s, const nvmtl_op_call *c, const nvmtl_op_need *n, char *out, size_t cap) {
    char name[256]; const char *a = c->open + 1, *eol = a + strcspn(a, "\n"), *e = NULL;
    for (int k = 0; *a != ')'; k++, a = *e == ',' ? e + 2 : e) if (!(e = nvmtl_tt_argument_end(a, eol)) || k == n->argument) break;
    nvmtl_op_pointer *p = e && *a != ')' && nvmtl_tt_last_name(a, e, name) ? nvmtl_op_find(s, c->from, name) : NULL;
    if (!p || !nvmtl_op_root(p) || p->type != n->type) return NULL;
    if (p->object >= 0) {
        const nvmtl_op_fill *f = NULL;
        for (int i = 0; i < s->nf; i++) if (s->f[i].object == p->object && nvmtl_op_overlap(s->f[i].path, n->path)) { if (f) return NULL; f = &s->f[i]; }
        if (!f || strcmp(f->path, n->path) || f->stores != 1 || f->space != n->space || f->at > c->l) return NULL;
        if (!nvmtl_op_buffer(s, &s->m.f[c->from], f->value)) return NULL;
        snprintf(out, cap, "%s", f->value); return out;
    }
    for (int i = 0; i < s->nn; i++) if (s->n[i].fn == c->from && s->n[i].argument == p->argument && !strcmp(s->n[i].path, n->path)) { snprintf(out, cap, "%%nvmtl.op.%d", i); return s->n[i].good && s->n[i].space == n->space ? out : NULL; }
    return NULL;
}
static void nvmtl_op_decide(nvmtl_op_state *s) {
    char v[256];
    for (int more = 1; more && !s->bad; ) {   // what a function hands on, its callers have to hand it
        more = 0;
        for (int c = 0; c < s->nc; c++) for (int i = 0; i < s->nn && !s->bad; i++) if (s->n[i].fn == s->c[c].to) {
            const nvmtl_op_need n = s->n[i]; char name[256]; const char *a = s->c[c].open + 1, *eol = a + strcspn(a, "\n"), *e = NULL;
            for (int k = 0; *a != ')'; k++, a = *e == ',' ? e + 2 : e) if (!(e = nvmtl_tt_argument_end(a, eol)) || k == n.argument) break;
            nvmtl_op_pointer *p = e && *a != ')' && nvmtl_tt_last_name(a, e, name) ? nvmtl_op_find(s, s->c[c].from, name) : NULL;
            if (p && p->argument >= 0 && nvmtl_op_root(p) && p->type == n.type) nvmtl_op_want(s, s->c[c].from, p->argument, p->type, n.path, n.space, &more);
        }
    }
    for (int i = 0; i < s->nn; i++) {
        const nvmtl_tt_function *f = &s->m.f[s->n[i].fn]; int called = 0;
        if (!nvmtl_op_internal(f) || nvmtl_op_forbidden(s, s->n[i].type, s->n[i].path)) s->n[i].good = 0;
        for (int c = 0; c < s->nc; c++) called += s->c[c].to == s->n[i].fn;
        int named = -1; const size_t n = strlen(f->name);   // a use of its address is a call from elsewhere
        for (const char *u = s->m.ll; (u = strstr(u, f->name)); u += n) if (u > s->m.ll && u[-1] == '@' && !nvmtl_bu_name_char((unsigned char)u[n])) named++;
        if (!called || named != called) s->n[i].good = 0;
    }
    for (int more = 1; more; ) {
        more = 0;
        for (int i = 0; i < s->nn; i++) for (int c = 0; s->n[i].good && c < s->nc; c++)
            if (s->c[c].to == s->n[i].fn && !nvmtl_op_value(s, &s->c[c], &s->n[i], v, sizeof v)) { s->n[i].good = 0; more = 1; }
    }
}
static const char *nvmtl_op_close(const char *open) {   // the parenthesis behind the arguments
    const char *a = open + 1, *eol = a + strcspn(a, "\n");
    while (*a != ')') { if (!(a = nvmtl_tt_argument_end(a, eol))) return NULL; if (*a == ',') a += 2; }
    return a;
}
// [l, end) with each loaded pointer that is an argument now under its new name. The load itself stays, unused, so that
// numbered values keep their numbers.
static void nvmtl_op_names(nvmtl_op_state *s, nvmtl_ab_out *o, int fn, const char *l, const char *end, const char **done) {
    char name[256]; const char *b = l, *at;
    while (s->nl && (b = nvmtl_tt_token(b, end, name, &at))) for (int i = 0; at != l + 2 && i < s->nl; i++) if (s->ld[i].fn == fn && !strcmp(s->ld[i].name, name)) {
        nvmtl_ab_put(o, *done, (size_t)(at - *done)); nvmtl_ab_f(o, "%%nvmtl.op.%d", s->ld[i].need); *done = b; break;
    }
}
static void nvmtl_op_loads(nvmtl_op_state *s) {
    int space; nvmtl_op_pointer *p;
    for (int fn = 0; fn < s->m.nf; fn++) for (const char *l = strchr(s->m.f[fn].define, '\n') + 1, *next; l < s->m.f[fn].stop && !s->bad; l = next) {
        const char *eol = l + strcspn(l, "\n"); next = eol + 1;
        if (!(p = nvmtl_op_load(s, fn, l, eol, &space))) continue;
        for (int i = 0; i < s->nn; i++) if (s->n[i].good && s->n[i].fn == fn && s->n[i].argument == p->argument && !strcmp(s->n[i].path, p->path)) {
            nvmtl_op_loaded v = { .fn = fn, .need = i }; if (!nvmtl_sa_name(l + 2, v.name, sizeof v.name)) { s->bad = 1; return; }
            NVMTL_OP_ADD(s, ld, nl, cl, v);
        }
    }
}
static void nvmtl_op_write(nvmtl_op_state *s, nvmtl_ab_out *o) {
    const char *done = s->m.ll; char v[256]; int c = 0;   // the calls are listed in the order of the text
    for (int fn = 0; fn < s->m.nf; fn++) {
        const nvmtl_tt_function *f = &s->m.f[fn]; const char *close = nvmtl_op_close(strchr(strstr(f->define, " @"), '('));
        if (!close) { o->bad = 1; return; }
        nvmtl_ab_put(o, done, (size_t)(close - done)); done = close;
        for (int i = 0; i < s->nn; i++) if (s->n[i].good && s->n[i].fn == fn) nvmtl_ab_f(o, ", ptr addrspace(%d) %%nvmtl.op.%d", s->n[i].space, i);
        for (const char *l = strchr(f->define, '\n') + 1, *next; l < f->stop; l = next) {
            const char *eol = l + strcspn(l, "\n"); next = eol + 1;
            if (c < s->nc && s->c[c].l == l) {
                if (!(close = nvmtl_op_close(s->c[c].open))) { o->bad = 1; return; }
                nvmtl_op_names(s, o, fn, l, close, &done);
                nvmtl_ab_put(o, done, (size_t)(close - done)); done = close;
                for (int i = 0; i < s->nn; i++) if (s->n[i].good && s->n[i].fn == s->c[c].to) {
                    if (!nvmtl_op_value(s, &s->c[c], &s->n[i], v, sizeof v)) { o->bad = 1; return; }
                    nvmtl_ab_f(o, ", ptr addrspace(%d) %s", s->n[i].space, v);
                }
                c++; continue;
            }
            nvmtl_op_names(s, o, fn, l, eol, &done);
        }
    }
    nvmtl_ab_put(o, done, strlen(done));
}
// The rewritten module (malloc'd), or NULL when nothing needs it. Kernels address buffers in another way and are left alone.
static char *nvmtl_object_pointers(const char *ll) {
    if (!ll || strstr(ll, "!air.kernel") || !strstr(ll, "= alloca %") || !strstr(ll, " = load ptr addrspace(") || !strstr(ll, "  store ptr addrspace(")) return NULL;
    nvmtl_op_state s = { .m = { ll, NULL, 0, 0 } }; nvmtl_ab_out o = { 0 }; char *made = NULL; int any = 0;
    for (const char *d = ll; (d = strstr(d, "\ndefine ")); d++) s.m.nf++;
    if (s.m.nf < 2 || s.m.nf > 1024 || !(s.m.f = calloc((size_t)s.m.nf, sizeof *s.m.f))) return NULL;
    int i = 0;
    for (const char *d = ll; !s.bad && (d = strstr(d, "\ndefine ")); i++) {
        nvmtl_tt_function *f = &s.m.f[i]; f->define = ++d; const char *e = d + strcspn(d, "\n"), *at = strstr(d, " @"), *stop = strstr(d, "\n}"), *p = at ? strchr(at, '(') : NULL;
        if (!p || p > e || !stop || p - at - 2 >= (long)sizeof f->name) { s.bad = 1; break; }
        memcpy(f->name, at + 2, (size_t)(p - at - 2)); f->stop = stop + 1; d = stop;
    }
    for (i = 0; !s.bad && i < s.m.nf; i++) for (const char *c = strchr(s.m.f[i].define, '\n'); (c = strstr(c, "call ")) && c < s.m.f[i].stop; c++) {
        const char *l = c, *open; while (l[-1] != '\n') l--;
        const char *eol = c + strcspn(c, "\n"); nvmtl_tt_function *g = nvmtl_tt_callee(&s.m, l, eol, &open);
        if (g) { nvmtl_op_call k = { l, open, i, (int)(g - s.m.f) }; NVMTL_OP_ADD(&s, c, nc, cc, k); }
        c = eol;
    }
    if (!s.bad && s.nc) { nvmtl_op_follow(&s); if (!s.bad) nvmtl_op_uses(&s); if (!s.bad && s.nn) nvmtl_op_decide(&s); }
    for (i = 0; i < s.nn; i++) any |= s.n[i].good;
    if (!s.bad && any) nvmtl_op_loads(&s);
    if (!s.bad && any) { nvmtl_op_write(&s, &o); if (o.bad) free(o.p); else made = o.p; }
    free(s.m.f); free(s.p); free(s.f); free(s.b); free(s.n); free(s.c); free(s.ld); return made;
}
