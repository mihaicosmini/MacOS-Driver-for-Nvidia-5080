#pragma once
// Textures and samplers kept in a table of pointers. Chromium's WebGL (ANGLE) passes `uniform sampler2D t[3]` this way:
//     %envs = alloca %Envs                                          ; { [3 x { ptr, ptr }] }
//     store ptr %textures, ptr %1                                   ; the address of an element of a byval array
//     call fastcc void @main_helper(..., ptr %envs)
// and the helper loads the pointer, then the texture. The translator resolves a table that stays in one function. It refused
// the shader when the table goes to a helper, when it is read at an index known only on the card, and for an array of one
// sampler, which it binds as one sampler but reads as an array. Chromium then drops the whole WebGL context.
// Here each entry is loaded once, where the table is filled. A helper takes the entries as arguments in place of the table.
// A run-time index makes the call run once per entry (such calls only read) and selects the result; an index past the end,
// undefined in Metal, picks the last entry. An array of one sampler becomes a sampler. A module that needs none of the
// three, or uses a table in a way this does not know (one filled in a loop, say), is left as it was.
#include "nvmtl_air_addresses.h"
#define NVMTL_TT_SLOTS 96     // chosen: a stage has 31 sampler2D of ANGLE's at most, two entries each
#define NVMTL_TT_DYNAMIC 32

enum { NVMTL_TT_TABLE = 1, NVMTL_TT_ADDRESS, NVMTL_TT_HANDLE };   // into the table, of a texture (what the table holds), a texture
typedef struct { char name[200], index[200], bits[8]; int kind, slot, span, stride, count; } nvmtl_tt_value;   // count: entries a run-time index picks from, or 0
typedef struct { char value[240]; int space; } nvmtl_tt_slot;
typedef struct { int argument, n, space[NVMTL_TT_SLOTS]; } nvmtl_tt_request;   // what replaces an argument
typedef struct { const char *define, *stop; char name[400]; nvmtl_tt_request *want; int wants, asked, done; nvmtl_ab_out out; } nvmtl_tt_function;
typedef struct { const char *ll; nvmtl_tt_function *f; int nf, needed; } nvmtl_tt_module;
typedef struct { nvmtl_tt_value *v; int nv, cap; nvmtl_tt_slot slot[NVMTL_TT_SLOTS]; int slots; } nvmtl_tt_state;

static const char *nvmtl_tt_named(const char *ll, const char *type) {   // what %name or %"name" is a name for
    const size_t n = type[1] == '"' ? strcspn(type + 2, "\"") + 3 : 1 + strspn(type + 1, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._$-");
    for (const char *p = ll; (p = strstr(p, "\n%")); p++) if (!strncmp(p + 1, type, n) && !strncmp(p + 1 + n, " = type ", 8)) return p + n + 9;
    return NULL;
}
static const char *nvmtl_tt_behind(const char *p) {   // the character behind the type at p
    int depth = 0;
    for (; *p && *p != '\n'; p++) {
        if (*p == '"') { p++; while (*p && *p != '"') p++; if (!*p) return p; continue; }
        if (strchr("[{<(", *p)) depth++;
        else if (strchr("]}>)", *p)) { if (!depth) return p; if (!--depth && p[1] != ' ') return p + 1; }
        else if (!depth && *p == ',') return p;
        if (!depth && *p == ' ' && strncmp(p, " addrspace(", 11)) return p;
    }
    return p;
}
// Pointers in the type at t, or -1 when it holds anything else.
static int nvmtl_tt_leaves(const char *ll, const char *t, int depth) {
    if (!t || depth > 16) return -1;
    if (!strncmp(t, "ptr", 3)) return strncmp(t + 3, " addrspace(", 11) ? 1 : -1;
    if (*t == '%') return nvmtl_tt_leaves(ll, nvmtl_tt_named(ll, t), depth + 1);
    if (*t == '[') {
        char *e; const long n = strtol(t + 1, &e, 10); if (n < 1 || n > NVMTL_TT_SLOTS || strncmp(e, " x ", 3)) return -1;
        const int one = nvmtl_tt_leaves(ll, e + 3, depth + 1); return one < 0 || one * n > NVMTL_TT_SLOTS ? -1 : (int)(one * n);
    }
    if (strncmp(t, "{ ", 2)) return -1;
    int sum = 0;
    for (const char *m = t + 2; ; m += 2) {
        const int one = nvmtl_tt_leaves(ll, m, depth + 1); if (one < 0 || (sum += one) > NVMTL_TT_SLOTS) return -1;
        m = nvmtl_tt_behind(m); if (*m != ',') return sum;
    }
}
static nvmtl_tt_value *nvmtl_tt_find(nvmtl_tt_state *s, const char *name) { for (int i = 0; i < s->nv; i++) if (!strcmp(s->v[i].name, name)) return &s->v[i]; return NULL; }
static int nvmtl_tt_add(nvmtl_tt_state *s, nvmtl_tt_value v, const char *name) {
    if (nvmtl_tt_find(s, name)) return 0;
    if (s->nv == s->cap) { nvmtl_tt_value *g = realloc(s->v, (size_t)(s->cap = s->cap * 2 + 64) * sizeof *g); if (!g) return -1; s->v = g; }
    if (strlen(name) >= sizeof v.name) return -1;
    snprintf(v.name, sizeof v.name, "%s", name); s->v[s->nv++] = v; return 1;
}
// The next %name in [p, end) into out; the character behind it, or NULL.
static const char *nvmtl_tt_token(const char *p, const char *end, char *out, const char **at) {
    for (; (p = memchr(p, '%', (size_t)(end - p))); p++) { const char *b = nvmtl_sa_name(p, out, 256); if (b) { *at = p; return b; } if (p[1] == '"') { p = memchr(p + 2, '"', (size_t)(end - p - 2)); if (!p) return NULL; } }
    return NULL;
}
static int nvmtl_tt_touches(nvmtl_tt_state *s, const char *l, const char *eol) {
    char n[256]; const char *at; while ((l = nvmtl_tt_token(l, eol, n, &at))) if (nvmtl_tt_find(s, n)) return 1;
    return 0;
}
// The value a getelementptr (text behind "getelementptr ") makes of v; 0 when it is not an entry of the table.
static int nvmtl_tt_step(const char *ll, const char *g, const char *eol, nvmtl_tt_value *v) {
    if (!strncmp(g, "inbounds ", 9)) g += 9;
    const char *t = g, *i = nvmtl_tt_behind(g); int first = 1, total = v->slot + v->span;
    if (strncmp(i, ", ptr %", 7) || !(i = strchr(i + 2, ','))) return 0;
    while (i < eol && !strncmp(i, ", ", 2) && i[2] == 'i') {
        const char *n = strchr(i, ' '); if (!n || !(n = strchr(n + 1, ' '))) return 0; n++;
        char *e; long k = 0; const int dynamic = *n == '%'; char name[256];
        if (dynamic) { const char *b = nvmtl_sa_name(n, name, 200); if (!b) return 0; e = (char *)b; } else { k = strtol(n, &e, 10); if (e == n) return 0; }
        if (v->kind == NVMTL_TT_ADDRESS) { if (dynamic || k) return 0; i = e; continue; }
        while (*t == '%' && !first) if (!(t = nvmtl_tt_named(ll, t))) return 0;
        const char *element = t;
        if (!first) {
            if (*t == '[') { char *x; const long many = strtol(t + 1, &x, 10); element = x + 3; if (dynamic) { if (many > NVMTL_TT_DYNAMIC) return 0; v->count = (int)many; } else if (k < 0 || k >= many) return 0; }
            else if (!strncmp(t, "{ ", 2) && !dynamic && k >= 0) { for (element = t + 2; k; k--) { const int one = nvmtl_tt_leaves(ll, element, 0); if (one < 0) return 0; v->slot += one; element = nvmtl_tt_behind(element); if (*element != ',') return 0; element += 2; } }
            else return 0;
        } else if (dynamic) return 0;
        const int one = nvmtl_tt_leaves(ll, element, 0); if (one < 0) return 0;
        if (dynamic) {
            if (*v->index) return 0;
            snprintf(v->index, sizeof v->index, "%s", name); snprintf(v->bits, sizeof v->bits, "%.*s", (int)(n - i - 3), i + 2); v->stride = one;
        } else v->slot += (int)k * one;
        t = element; v->span = one; first = 0; i = e;
        if (v->slot < 0 || v->slot + (v->count ? v->stride * (v->count - 1) : 0) + one > total) return 0;
    }
    return i == eol || !strncmp(i, ", !", 3);
}
// The address space of the texture (1) or sampler (2) at the address `name`: an array argument, an element of one, or an alloca.
static int nvmtl_tt_space(const char *ll, const char *define, const char *stop, const char *name) {
    const char *d = nvmtl_ad_def(define, stop, name), *e, *p;
    if (!d) {
        e = define + strcspn(define, "\n"); const char *u = nvmtl_sa_use(define, e, name), *b = NULL;
        for (p = define; u && (p = strstr(p, "byval([")) && p < u; p++) b = p;
        return b && (p = strstr(b, " x ptr addrspace(")) && p < u && !memchr(b, '%', (size_t)(u - b)) ? p[17] - '0' : 0;
    }
    if (!strncmp(d, "getelementptr ", 14)) { p = d + 14; if (!strncmp(p, "inbounds ", 9)) p += 9; if (*p != '[') return 0; p = strstr(p, " x "); e = d + strcspn(d, "\n"); return p && p < e && !strncmp(p + 3, "ptr addrspace(", 14) ? p[17] - '0' : 0; }
    if (!strncmp(d, "alloca %", 8)) { p = nvmtl_tt_named(ll, d + 7); return p && !strncmp(p, "{ ptr addrspace(", 16) && p[17] == ')' && p[18] == ' ' && p[19] == '}' ? p[16] - '0' : 0; }
    return 0;
}
// Everything of one function that comes from a table, in s. 0 when a use is not known.
static int nvmtl_tt_collect(nvmtl_tt_module *m, nvmtl_tt_function *f, nvmtl_tt_state *s) {
    const char *body = strchr(f->define, '\n') + 1; char name[256], from[256]; int filled[NVMTL_TT_SLOTS] = { 0 };
    for (int i = 0; i < s->slots; i++) filled[i] = 1;
    for (int more = 1; more; ) {
        more = 0; int entry = 1;
        for (const char *l = body, *next; l < f->stop; l = next) {
            const char *eol = l + strcspn(l, "\n"), *p, *d; next = eol + 1;
            if (!strncmp(l, "  br ", 5) || !strncmp(l, "  switch ", 9)) entry = 0;
            if (!strncmp(l, "  store ptr %", 13) && (p = nvmtl_sa_name(l + 12, from, sizeof from)) && !strncmp(p, ", ptr %", 7) && nvmtl_sa_name(p + 6, name, sizeof name)) {
                nvmtl_tt_value *t = nvmtl_tt_find(s, name), *h = nvmtl_tt_find(s, from); if (!t) continue;
                if (t->kind != NVMTL_TT_TABLE || t->count || !entry) return 0;
                nvmtl_tt_slot *slot = &s->slot[t->slot]; if (filled[t->slot] == 1 + (int)(l - f->define)) continue;
                if (filled[t->slot]) return 0;
                if (h) { if (h->kind != NVMTL_TT_ADDRESS || h->count) return 0; *slot = s->slot[h->slot]; }
                else { slot->space = nvmtl_tt_space(m->ll, f->define, f->stop, from); if (slot->space != 1 && slot->space != 2) return 0; snprintf(slot->value, sizeof slot->value, "%%nvmtl.tv.%d", t->slot); }
                filled[t->slot] = 1 + (int)(l - f->define); more = 1; continue;
            }
            if (strncmp(l, "  %", 3) || !(p = nvmtl_sa_name(l + 2, name, sizeof name)) || strncmp(p, " = ", 3) || nvmtl_tt_find(s, name)) continue;
            d = p + 3; nvmtl_tt_value v = { 0 }, *w = NULL;
            if (!strncmp(d, "alloca ", 7)) {
                const int n = nvmtl_tt_leaves(m->ll, d + 7, 0); if (n < 1 || !strncmp(d + 7, "ptr", 3)) continue;
                if (s->slots + n > NVMTL_TT_SLOTS) return 0;
                v.kind = NVMTL_TT_TABLE; v.slot = s->slots; v.span = n; s->slots += n;
            } else if (!strncmp(d, "bitcast ptr %", 13)) { p = nvmtl_sa_name(d + 12, from, sizeof from); if (!p || strncmp(p, " to ptr", 7) || !(w = nvmtl_tt_find(s, from))) continue; v = *w; }
            else if (!strncmp(d, "getelementptr ", 14)) {
                p = strstr(d, ", ptr %"); if (!p || p > eol || !nvmtl_sa_name(p + 6, from, sizeof from) || !(w = nvmtl_tt_find(s, from))) continue;
                v = *w; if (v.kind == NVMTL_TT_HANDLE || !nvmtl_tt_step(m->ll, d + 14, eol, &v)) return 0;
            } else if (!strncmp(d, "load ptr", 8)) {
                p = strstr(d, ", ptr %"); if (!p || p > eol || !nvmtl_sa_name(p + 6, from, sizeof from) || !(w = nvmtl_tt_find(s, from))) continue;
                v = *w; const int space = !strncmp(d + 8, " addrspace(", 11) ? d[19] - '0' : 0;
                if (v.kind != (space ? NVMTL_TT_ADDRESS : NVMTL_TT_TABLE)) return 0;
                v.kind++; if (space && s->slot[v.slot].space && s->slot[v.slot].space != space) return 0;
            } else continue;
            if (nvmtl_tt_add(s, v, name) < 0) return 0;
            more = 1;
        }
    }
    return 1;
}
static const char *nvmtl_tt_entry(nvmtl_tt_state *s, const nvmtl_tt_value *v, int k) { const nvmtl_tt_slot *t = &s->slot[v->slot + k * v->stride]; return t->space ? t->value : NULL; }
static void nvmtl_tt_line(nvmtl_ab_out *o, nvmtl_tt_state *s, const char *l, const char *end, int k) {   // [l, end) with each texture's own name
    char n[256]; const char *at, *b;
    while ((b = nvmtl_tt_token(l, end, n, &at))) {
        const nvmtl_tt_value *v = nvmtl_tt_find(s, n); nvmtl_ab_put(o, l, (size_t)(at - l));
        if (v) { const char *e = nvmtl_tt_entry(s, v, v->count ? k : 0); if (e && v->kind == NVMTL_TT_HANDLE) nvmtl_ab_f(o, "%s", e); else o->bad = 1; } else nvmtl_ab_put(o, at, (size_t)(b - at));
        l = b;
    }
    nvmtl_ab_put(o, l, (size_t)(end - l));
}
// A call that reads the texture a run-time index picks.
static int nvmtl_tt_each(nvmtl_ab_out *o, nvmtl_tt_state *s, const char *l, const char *eol, const nvmtl_tt_value *v, int serial) {
    char result[256], type[64], part[64]; const char *p = nvmtl_sa_name(l + 2, result, sizeof result), *c, *at; const int n = v->count;
    if (strncmp(l, "  %", 3) || !p || strncmp(p, " = ", 3)) return 0;
    p += 3; c = !strncmp(p, "tail call ", 10) ? p + 10 : !strncmp(p, "call ", 5) ? p + 5 : NULL; at = c ? strstr(c, " @air.") : NULL;
    if (!at || at > eol || (strncmp(at + 6, "sample_", 7) && strncmp(at + 6, "read_", 5) && strncmp(at + 6, "gather_", 7) && strncmp(at + 6, "get_", 4))) return 0;
    if (at - c >= (long)sizeof type || (*c != '{' && *c != '<' && memchr(c, ' ', (size_t)(at - c)))) return 0;
    memcpy(type, c, (size_t)(at - c)); type[at - c] = 0;
    for (int k = 0; k < n; k++) {
        if (k < n - 1) nvmtl_ab_f(o, "  %%nvmtl.tt%d.c%d = icmp eq %s %s, %d\n", serial, k, v->bits, v->index, k);
        nvmtl_ab_f(o, "  %%nvmtl.tt%d.%d = ", serial, k); nvmtl_tt_line(o, s, p, eol, k); nvmtl_ab_f(o, "\n");
    }
    const int whole = *type != '{'; long parts = 1; if (!whole) for (parts = 0; nvmtl_sa_element(type, type + strlen(type), parts, part, sizeof part); parts++) { }
    for (long j = 0; j < parts; j++) {
        if (whole) snprintf(part, sizeof part, "%s", type); else nvmtl_sa_element(type, type + strlen(type), j, part, sizeof part);
        char before[96];
        for (int k = n - 1; k >= 0; k--) {
            char one[96]; snprintf(one, sizeof one, "%%nvmtl.tt%d.%d", serial, k);
            if (!whole) { nvmtl_ab_f(o, "  %s.e%ld = extractvalue %s %s, %ld\n", one, j, type, one, j); snprintf(one, sizeof one, "%%nvmtl.tt%d.%d.e%ld", serial, k, j); }
            if (k == n - 1) { snprintf(before, sizeof before, "%s", one); continue; }
            char to[300]; if (whole && !k) snprintf(to, sizeof to, "%s", result); else snprintf(to, sizeof to, "%%nvmtl.tt%d.s%d.e%ld", serial, k, j);
            nvmtl_ab_f(o, "  %s = select i1 %%nvmtl.tt%d.c%d, %s %s, %s %s\n", to, serial, k, part, one, part, before); if (!whole || k) snprintf(before, sizeof before, "%s", to);
        }
        if (whole) continue;
        nvmtl_ab_f(o, "  "); if (j == parts - 1) nvmtl_ab_f(o, "%s", result); else nvmtl_ab_f(o, "%%nvmtl.tt%d.r%ld", serial, j);
        nvmtl_ab_f(o, " = insertvalue %s ", type); if (j) nvmtl_ab_f(o, "%%nvmtl.tt%d.r%ld", serial, j - 1); else nvmtl_ab_f(o, "undef"); nvmtl_ab_f(o, ", %s %s, %ld\n", part, before, j);
    }
    return n > 1;
}
static nvmtl_tt_function *nvmtl_tt_callee(nvmtl_tt_module *m, const char *l, const char *eol, const char **open) {
    const char *at = strstr(l, " @"), *p; if (!at || at > eol || !(p = strchr(at, '(')) || p > eol) return NULL;
    for (int i = 0; i < m->nf; i++) if (strlen(m->f[i].name) == (size_t)(p - at - 2) && !strncmp(at + 2, m->f[i].name, (size_t)(p - at - 2))) { *open = p; return &m->f[i]; }
    return NULL;
}
static const char *nvmtl_tt_argument_end(const char *p, const char *eol) {   // the comma or parenthesis behind the argument at p
    for (int depth = 0; p < eol; p++) { if (*p == '"') { p = memchr(p + 1, '"', (size_t)(eol - p - 1)); if (!p) return NULL; } else if (strchr("([{<", *p)) depth++; else if (strchr(")]}>", *p) && depth) depth--; else if (!depth && (*p == ',' || *p == ')')) return p; }
    return NULL;
}
static int nvmtl_tt_last_name(const char *p, const char *end, char *out) { const char *e = end; while (e > p && *e != ' ') e--; return *++e == '%' && nvmtl_sa_name(e, out, 256) == end; }
// A call that hands a table, or an address out of one, to a function of this module.
static int nvmtl_tt_pass(nvmtl_tt_module *m, nvmtl_ab_out *o, nvmtl_tt_state *s, const char *l, const char *eol) {
    const char *open, *a; nvmtl_tt_function *g = nvmtl_tt_callee(m, l, eol, &open); if (!g || g->done) return 0;
    char name[256]; nvmtl_tt_request want[8]; int wants = 0; nvmtl_ab_put(o, l, (size_t)(open + 1 - l)); a = open + 1;
    for (int k = 0; *a != ')'; k++) {
        const char *e = nvmtl_tt_argument_end(a, eol); if (!e) return 0;
        nvmtl_tt_value *v = nvmtl_tt_last_name(a, e, name) ? nvmtl_tt_find(s, name) : NULL; if (k) nvmtl_ab_f(o, ", ");
        if (!v) { if (nvmtl_tt_touches(s, a, e)) return 0; nvmtl_ab_put(o, a, (size_t)(e - a)); }
        else {
            if (v->count) return 0;
            const int n = v->kind == NVMTL_TT_TABLE ? v->span : 1;
            for (int i = 0; i < n; i++) if (!s->slot[v->slot + i].space) return 0;
            if (v->kind != NVMTL_TT_HANDLE) { if (wants == 8) return 0; want[wants].argument = k; want[wants].n = n; for (int i = 0; i < n; i++) want[wants].space[i] = s->slot[v->slot + i].space; wants++; }
            for (int i = 0; i < n; i++) nvmtl_ab_f(o, "%sptr addrspace(%d) %s", i ? ", " : "", s->slot[v->slot + i].space, s->slot[v->slot + i].value);
        }
        a = e; if (*a == ',') a += 2;
    }
    nvmtl_tt_line(o, s, a, eol, 0); nvmtl_ab_f(o, "\n");
    if (!wants) return 1;
    if (g->asked++) { if (g->wants != wants) return 0; for (int i = 0; i < wants; i++) if (g->want[i].argument != want[i].argument || g->want[i].n != want[i].n || memcmp(g->want[i].space, want[i].space, (size_t)want[i].n * sizeof(int))) return 0; }
    else { if (!(g->want = malloc((size_t)wants * sizeof *want))) return 0; memcpy(g->want, want, (size_t)wants * sizeof *want); g->wants = wants; }
    m->needed = 1; return 1;
}
// The define line with the tables of its arguments spelled out.
static int nvmtl_tt_header(nvmtl_tt_module *m, nvmtl_tt_function *f, nvmtl_tt_state *s) {
    const char *eol = f->define + strcspn(f->define, "\n"), *a = strchr(strstr(f->define, " @"), '(') + 1; char name[256];
    nvmtl_ab_put(&f->out, f->define, (size_t)(a - f->define));
    for (int k = 0, w = 0; *a != ')'; k++) {
        const char *e = nvmtl_tt_argument_end(a, eol), *b; if (!e) return 0;
        if (k) nvmtl_ab_f(&f->out, ", ");
        if (w < f->wants && f->want[w].argument == k) {
            const nvmtl_tt_request *r = &f->want[w++]; nvmtl_tt_value v = { 0 }; if (!nvmtl_tt_last_name(a, e, name) || strncmp(a, "ptr ", 4) || !strncmp(a, "ptr addrspace(", 14) || s->slots + r->n > NVMTL_TT_SLOTS || strlen(name) > 200) return 0;
            for (int i = 0; i < r->n; i++) { nvmtl_tt_slot *t = &s->slot[s->slots + i]; t->space = r->space[i]; snprintf(t->value, sizeof t->value, "%%nvmtl.tp.%s.%d", name + 1, i); nvmtl_ab_f(&f->out, "%sptr addrspace(%d) %s", i ? ", " : "", t->space, t->value); }
            // One entry can be a table of one or the address of a texture; how the first use reads it tells which
            v.kind = NVMTL_TT_TABLE; v.slot = s->slots; v.span = r->n; s->slots += r->n;
            if (r->n == 1) { char want[300]; snprintf(want, sizeof want, ", ptr %s", name); int table = 0; for (const char *u = eol; (u = nvmtl_sa_use(u, f->stop, name)); u++) { const char *l = u; while (l[-1] != '\n') l--; table |= strstr(l, " = load ptr, ") && strstr(l, " = load ptr, ") < u; if (strstr(l, " = getelementptr ") && strstr(l, " = getelementptr ") < u) { const char *t = strstr(l, " = getelementptr ") + 17; if (!strncmp(t, "inbounds ", 9)) t += 9; table |= nvmtl_tt_leaves(m->ll, t, 0) > 0; } } if (!table) v.kind = NVMTL_TT_ADDRESS; }
            if (nvmtl_tt_add(s, v, name) != 1) return 0;
        } else if ((b = strstr(a, "byval([1 x ptr addrspace(2)])")) && b < e && nvmtl_tt_last_name(a, e, name) && s->slots < NVMTL_TT_SLOTS && strlen(name) < 200) {
            nvmtl_tt_slot *t = &s->slot[s->slots]; t->space = 2; snprintf(t->value, sizeof t->value, "%s", name);
            nvmtl_tt_value v = { .kind = NVMTL_TT_ADDRESS, .slot = s->slots++, .span = 1 }; if (nvmtl_tt_add(s, v, name) != 1) return 0;
            nvmtl_ab_f(&f->out, "ptr addrspace(2) %s", name); m->needed = 1;
        } else nvmtl_ab_put(&f->out, a, (size_t)(e - a));
        a = e; if (*a == ',') a += 2;
    }
    nvmtl_ab_put(&f->out, a, (size_t)(eol + 1 - a)); return 1;
}
static int nvmtl_tt_rewrite(nvmtl_tt_module *m, nvmtl_tt_function *f, int *serial) {
    nvmtl_tt_state s = { 0 }; char name[256], from[256]; f->done = 1;
    int good = nvmtl_tt_header(m, f, &s) && nvmtl_tt_collect(m, f, &s);
    for (const char *l = strchr(f->define, '\n') + 1, *next; good && l < f->stop; l = next) {
        const char *eol = l + strcspn(l, "\n"), *p, *at; next = eol + 1;
        if (!s.nv || !nvmtl_tt_touches(&s, l, eol)) { nvmtl_ab_put(&f->out, l, (size_t)(next - l)); continue; }
        if (!strncmp(l, "  %", 3) && (p = nvmtl_sa_name(l + 2, name, sizeof name)) && !strncmp(p, " = ", 3) && nvmtl_tt_find(&s, name)) continue;   // read through its entry
        if ((p = strstr(l, "@llvm.lifetime.")) && p < eol) continue;
        if (!strncmp(l, "  store ptr %", 13)) {
            p = nvmtl_sa_name(l + 12, from, sizeof from); if (!p || !nvmtl_sa_name(p + 6, name, sizeof name)) { good = 0; break; }
            const nvmtl_tt_value *t = nvmtl_tt_find(&s, name); if (!t || t->kind != NVMTL_TT_TABLE) { good = 0; break; }
            if (!nvmtl_tt_find(&s, from)) nvmtl_ab_f(&f->out, "  %s = load ptr addrspace(%d), ptr %s, align 8\n", s.slot[t->slot].value, s.slot[t->slot].space, from);
            continue;
        }
        nvmtl_tt_value *dynamic = NULL; char n[256];
        for (p = l; good && (p = nvmtl_tt_token(p, eol, n, &at)); ) {
            nvmtl_tt_value *v = nvmtl_tt_find(&s, n); if (!v || !v->count) continue;
            if (v->kind != NVMTL_TT_HANDLE || (dynamic && (strcmp(dynamic->index, v->index) || dynamic->count != v->count))) good = 0; else dynamic = v;
        }
        if (!good) break;
        const char *open;
        if (dynamic) { good = nvmtl_tt_each(&f->out, &s, l, eol, dynamic, ++*serial); m->needed = 1; }
        else if (nvmtl_tt_callee(m, l, eol, &open)) good = nvmtl_tt_pass(m, &f->out, &s, l, eol);
        else nvmtl_tt_line(&f->out, &s, l, next, 0);
    }
    free(s.v); return good && !f->out.bad;
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_texture_tables(const char *ll) {
    if (!ll || !strstr(ll, "!\"air.sampler\"") || !strstr(ll, " byval([") || (!strstr(ll, "byval([1 x ptr addrspace(2)])") && !strstr(ll, "  store ptr %"))) return NULL;
    nvmtl_tt_module m = { ll, NULL, 0, 0 }; int good = 1, serial = 0, left; nvmtl_ab_out o = { 0 }; char *made = NULL;
    for (const char *d = ll; (d = strstr(d, "\ndefine ")); d++) m.nf++;
    if (!m.nf || m.nf > 1024 || !(m.f = calloc((size_t)m.nf, sizeof *m.f))) return NULL;
    int i = 0;
    for (const char *d = ll; good && (d = strstr(d, "\ndefine ")); i++) {
        nvmtl_tt_function *f = &m.f[i]; f->define = ++d; const char *e = d + strcspn(d, "\n"), *at = strstr(d, " @"), *stop = strstr(d, "\n}"), *p = at ? strchr(at, '(') : NULL;
        if (!p || p > e || !stop || p - at - 2 >= (long)sizeof f->name) { good = 0; break; }
        memcpy(f->name, at + 2, (size_t)(p - at - 2)); f->stop = stop + 1; d = stop;
    }
    // Callers first, so that a function is rewritten once everything it is handed is known
    unsigned char *calls = good ? calloc((size_t)m.nf, (size_t)m.nf) : NULL; int *count = good ? calloc((size_t)m.nf, sizeof *count) : NULL; good = good && calls && count;
    for (i = 0; good && i < m.nf; i++) for (const char *c = strchr(m.f[i].define, '\n'); (c = strstr(c, "call ")) && c < m.f[i].stop; c++) {
        const char *l = c, *open; while (l[-1] != '\n') l--;
        const char *eol = c + strcspn(c, "\n"); nvmtl_tt_function *g = nvmtl_tt_callee(&m, l, eol, &open); if (g) { calls[i * m.nf + (g - m.f)] = 1; count[g - m.f]++; } c = eol;
    }
    for (left = m.nf; good && left; left--) {
        int pick = -1; for (i = 0; i < m.nf && pick < 0; i++) if (!m.f[i].done) { int free_ = 1; for (int j = 0; j < m.nf; j++) free_ &= m.f[j].done || !calls[j * m.nf + i]; if (free_) pick = i; }
        good = pick >= 0 && (!m.f[pick].asked || m.f[pick].asked == count[pick]) && nvmtl_tt_rewrite(&m, &m.f[pick], &serial); nvmtl_ad_drop();
    }
    if (good && m.needed) {
        const char *done = ll;
        for (i = 0; i < m.nf; i++) { nvmtl_ab_put(&o, done, (size_t)(m.f[i].define - done)); nvmtl_ab_put(&o, m.f[i].out.p, m.f[i].out.n); done = m.f[i].stop; }
        nvmtl_ab_put(&o, done, strlen(done)); if (o.bad) free(o.p); else made = o.p;
    }
    for (i = 0; i < m.nf; i++) { free(m.f[i].want); free(m.f[i].out.p); }
    free(m.f); free(calls); free(count); nvmtl_ad_drop(); return made;
}
