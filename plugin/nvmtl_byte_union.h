#pragma once
// A struct that wraps one 16-byte vector and is read through byte pointers.
//
// The Simulator's ASTC decoder keeps a block in `union { uint4; uchar bytes[16]; }`. AIR has no unions, so the type
// arrives as `%union.Everything = type { <4 x i32> }` and `bytes[i]` indexes it with a run-time value. The translator
// builds that access on the declared struct and refuses its own result ("a struct member index must be an OpConstant").
// The Simulator then has no decoder: it divides by the missing pipeline's threadExecutionWidth, which is zero, and the
// process dies with SIGFPE (MercuryPosterExtension, on every wallpaper).
//
// The rewrite declares the same 16 bytes as `{ [16 x i8] }`. It is a retry for a module the translator has refused, so
// a module that translates today never reaches it. It touches a type only when every use of its name is one it knows
// how to carry over:
//   - `alloca %T, align N`: the alignment is spelled out, so the weaker natural alignment of bytes changes nothing;
//   - `getelementptr ... %T, ptr %p, <first>, i32 0`: the member still starts at byte 0;
//   - the same with one more CONSTANT index, a vector lane: it becomes the lane's byte offset.
// Any other use (the type inside another type, a load or store of the whole struct, a run-time lane) leaves it alone.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#define NVMTL_BU_BYTES 16
#define NVMTL_BU_MAX_TYPES 64

typedef struct { const char *name; size_t len; unsigned lane; int ok, used; } nvmtl_bu_type;

static int nvmtl_bu_name_char(int c) { return isalnum(c) || c == '_' || c == '.' || c == '$' || c == '-'; }
static const char *nvmtl_bu_eol(const char *p) { const char *e = strchr(p, '\n'); return e ? e : p + strlen(p); }
static int nvmtl_bu_skip(const char **p, const char *lit) {
    const size_t n = strlen(lit);
    if (strncmp(*p, lit, n)) return 0;
    *p += n; return 1;
}
static int nvmtl_bu_uint(const char **p, unsigned long *v) {
    if (!isdigit((unsigned char)**p)) return 0;
    char *e; *v = strtoul(*p, &e, 10); *p = e; return 1;
}
// `%name = type { <N x E> }` whose vector is exactly NVMTL_BU_BYTES long. `lane` gets the size of E.
static int nvmtl_bu_definition(const char *line, const char *eol, nvmtl_bu_type *t) {
    if (*line != '%') return 0;
    const char *p = line + 1;
    if (*p == '"') { p = memchr(p + 1, '"', (size_t)(eol - p - 1)); if (!p) return 0; p++; }
    else while (nvmtl_bu_name_char((unsigned char)*p)) p++;
    t->name = line; t->len = (size_t)(p - line);
    unsigned long n;
    if (!nvmtl_bu_skip(&p, " = type { <") || !nvmtl_bu_uint(&p, &n) || !nvmtl_bu_skip(&p, " x ")) return 0;
    static const struct { const char *s; unsigned bytes; } E[] = {
        {"i8> }", 1}, {"i16> }", 2}, {"half> }", 2}, {"i32> }", 4}, {"float> }", 4}, {"i64> }", 8} };
    for (size_t i = 0; i < sizeof E / sizeof E[0]; i++) {
        if (!nvmtl_bu_skip(&p, E[i].s)) continue;
        t->lane = E[i].bytes; t->ok = 1; t->used = 0;
        return p == eol && n * E[i].bytes == NVMTL_BU_BYTES;
    }
    return 0;
}
// The next use of the type's name in [p, end), or NULL. A longer name that begins with this one is not a use.
static const char *nvmtl_bu_find(const nvmtl_bu_type *t, const char *p, const char *end) {
    while (p + t->len <= end && (p = memchr(p, '%', (size_t)(end - p)))) {
        if (p + t->len <= end && !memcmp(p, t->name, t->len) &&
            (t->name[1] == '"' || !nvmtl_bu_name_char((unsigned char)p[t->len]))) return p;
        p++;
    }
    return NULL;
}
static int nvmtl_bu_preceded(const char *line, const char *use, const char *word) {
    const size_t n = strlen(word);
    return (size_t)(use - line) >= n && !memcmp(use - n, word, n);
}
// Whether this use can be carried over. For a constant lane, [*lane_at, *lane_end) is its digits and *lane its value.
static int nvmtl_bu_use_ok(const nvmtl_bu_type *t, const char *line, const char *use, const char *eol,
                           const char **lane_at, const char **lane_end, unsigned long *lane) {
    const char *p = use + t->len; unsigned long v;
    *lane_at = *lane_end = NULL; *lane = 0;
    if (nvmtl_bu_preceded(line, use, "= alloca ")) return nvmtl_bu_skip(&p, ", align ") && nvmtl_bu_uint(&p, &v) && v >= 1;
    if (!nvmtl_bu_preceded(line, use, "= getelementptr inbounds ") && !nvmtl_bu_preceded(line, use, "= getelementptr ")) return 0;
    if (!nvmtl_bu_skip(&p, ", ptr ")) return 0;
    if (nvmtl_bu_skip(&p, "addrspace(") && (!nvmtl_bu_uint(&p, &v) || !nvmtl_bu_skip(&p, ") "))) return 0;
    if (*p != '%' && *p != '@') return 0;
    for (p++; nvmtl_bu_name_char((unsigned char)*p); p++) {}
    if (!nvmtl_bu_skip(&p, ", i64 ") && !nvmtl_bu_skip(&p, ", i32 ")) return 0;   // whole elements: the size is unchanged
    if (*p == '%') p++;
    while (nvmtl_bu_name_char((unsigned char)*p)) p++;
    if (p == eol || *p == '!') return 1;
    if (!nvmtl_bu_skip(&p, ", i32 0")) return 0;                                  // the only member
    if (p == eol) return 1;
    if (!nvmtl_bu_skip(&p, ", i64 ") && !nvmtl_bu_skip(&p, ", i32 ")) return 0;
    *lane_at = p;
    if (!nvmtl_bu_uint(&p, lane) || p != eol || *lane >= NVMTL_BU_BYTES / t->lane) return 0;
    *lane_end = p;
    return 1;
}

// The rewritten module (malloc'd), or NULL when there is nothing to rewrite.
static char *nvmtl_byte_union_rewrite(const char *ll) {
    if (!ll) return NULL;
    nvmtl_bu_type t[NVMTL_BU_MAX_TYPES]; size_t nt = 0;
    for (const char *l = ll; *l; ) {
        const char *e = nvmtl_bu_eol(l);
        if (nt < NVMTL_BU_MAX_TYPES && nvmtl_bu_definition(l, e, &t[nt])) nt++;
        l = *e ? e + 1 : e;
    }
    if (!nt) return NULL;
    size_t grow = 0; int any = 0;
    for (const char *l = ll; *l; ) {
        const char *e = nvmtl_bu_eol(l);
        for (size_t i = 0; i < nt; i++) {
            if (l == t[i].name || !t[i].ok) continue;
            const char *u = nvmtl_bu_find(&t[i], l, e), *a, *z; unsigned long v;
            if (!u) continue;
            if (nvmtl_bu_find(&t[i], u + t[i].len, e) || !nvmtl_bu_use_ok(&t[i], l, u, e, &a, &z, &v)) t[i].ok = 0;
            else { t[i].used = 1; grow += 4; }
        }
        l = *e ? e + 1 : e;
    }
    for (size_t i = 0; i < nt; i++) { t[i].ok &= t[i].used; any |= t[i].ok; grow += 16; }
    if (!any) return NULL;
    char *out = malloc(strlen(ll) + grow + 1), *o = out;
    if (!out) return NULL;
    for (const char *l = ll; *l; ) {
        const char *e = nvmtl_bu_eol(l), *from = l;
        for (size_t i = 0; i < nt; i++) {
            if (!t[i].ok) continue;
            if (l == t[i].name) {
                memcpy(o, l, t[i].len); o += t[i].len;
                o += snprintf(o, 24, " = type { [%d x i8] }", NVMTL_BU_BYTES); from = e; break;
            }
            const char *u = nvmtl_bu_find(&t[i], l, e), *a, *z; unsigned long v;
            if (!u || !nvmtl_bu_use_ok(&t[i], l, u, e, &a, &z, &v) || !a) continue;
            memcpy(o, l, (size_t)(a - l)); o += a - l;
            o += snprintf(o, 4, "%lu", v * t[i].lane); from = z; break;
        }
        memcpy(o, from, (size_t)(e - from)); o += e - from;
        if (*e) *o++ = '\n';
        l = *e ? e + 1 : e;
    }
    *o = 0;
    return out;
}
// `select i1 %c, ptr %x, ptr %g` with `%g = getelementptr T, ptr %b, i64 %i`: the translator turns a select of pointers
// into a load through each and a select of the values, so the address the module did not choose is read as well. The same
// decoder forms partitionTables[-1024 * blocksize] for a block with one partition and never reads it; read on the GPU it
// faults the channel. Moved next to the select, with the index 0 while %g is not chosen, both loads stay in the buffers.
// Only for a %g that is used by that select alone.
static const char *nvmtl_bu_local(const char *p) {   // past `%name`, or NULL
    if (*p != '%') return NULL;
    const char *q = p + 1; while (nvmtl_bu_name_char((unsigned char)*q)) q++;
    return q == p + 1 ? NULL : q;
}
static const char *nvmtl_bu_pointer(const char *p) { // past `ptr ` or `ptr addrspace(N) `, or NULL
    unsigned long v;
    if (!nvmtl_bu_skip(&p, "ptr ")) return NULL;
    if (nvmtl_bu_skip(&p, "addrspace(") && (!nvmtl_bu_uint(&p, &v) || !nvmtl_bu_skip(&p, ") "))) return NULL;
    return p;
}
// Rewrites the first such select at or after *from. NULL when there is none; else a new module and *from at the select.
static char *nvmtl_guard_one_select(const char *ll, size_t *from) {
    const char *fn = ll;
    for (const char *l = ll; *l; ) {
        const char *e = nvmtl_bu_eol(l), *next = *e ? e + 1 : e;
        if (!strncmp(l, "define ", 7)) fn = l;
        const char *s = (size_t)(l - ll) >= *from && l[0] == ' ' && l[1] == ' ' ? nvmtl_bu_local(l + 2) : NULL;
        const char *c = s, *ce, *a[2], *ae[2];
        if (!s || !nvmtl_bu_skip(&c, " = select i1 ") || !(ce = nvmtl_bu_local(c)) || strncmp(ce, ", ", 2) ||
            !(a[0] = nvmtl_bu_pointer(ce + 2)) || !(ae[0] = nvmtl_bu_local(a[0])) || strncmp(ae[0], ", ", 2) ||
            !(a[1] = nvmtl_bu_pointer(ae[0] + 2)) || !(ae[1] = nvmtl_bu_local(a[1]))) { l = next; continue; }
        const char *end = strstr(l, "\n}"); if (!end) end = l + strlen(l);
        for (int k = 0; k < 2; k++) {
            const nvmtl_bu_type g = { a[k], (size_t)(ae[k] - a[k]), 0, 0, 0 };
            const char *def = nvmtl_bu_find(&g, fn, end), *u1 = def ? nvmtl_bu_find(&g, def + g.len, end) : NULL;
            if (!def || u1 != a[k] || nvmtl_bu_find(&g, u1 + g.len, end) || def - fn < 3 || memcmp(def - 3, "\n  ", 3)) continue;
            const char *p = def + g.len, *de = nvmtl_bu_eol(def), *b, *i, *ie;
            if (!nvmtl_bu_skip(&p, " = getelementptr ")) continue;
            const char *ptr = strstr(p, ", ptr ");
            if (!ptr || ptr >= de || !(b = nvmtl_bu_pointer(ptr + 2)) || !(b = nvmtl_bu_local(b)) ||
                strncmp(b, ", i64 ", 6) || !(ie = nvmtl_bu_local(i = b + 6)) || ie != de ||
                !strncmp(i, "%nvmtl.sel.", 11)) continue;   // guarded already
            const size_t cap = strlen(ll) + (size_t)(de - def) + 4 * g.len + 128;
            char *out = malloc(cap); if (!out) return NULL;
#define NVMTL_BU_S(x, y) (int)((y) - (x)), (x)
            const int head = snprintf(out, cap, "%.*s%.*s  %%nvmtl.sel.%.*s = select i1 %.*s, i64 %.*s, i64 %.*s\n  %.*s%%nvmtl.sel.%.*s\n",
                NVMTL_BU_S(ll, def - 2), NVMTL_BU_S(de + 1, l), (int)g.len - 1, g.name + 1, NVMTL_BU_S(c, ce),
                k ? 1 : (int)(ie - i), k ? "0" : i, k ? (int)(ie - i) : 1, k ? i : "0",
                NVMTL_BU_S(def, i), (int)g.len - 1, g.name + 1);
#undef NVMTL_BU_S
            memcpy(out + head, l, strlen(l) + 1);
            *from = (size_t)head;   // this select again: its other pointer may need the same
            return out;
        }
        l = next;
    }
    return NULL;
}
static char *nvmtl_guard_selected_index(char *ll) {   // takes and returns ownership
    size_t from = 0; char *n;
    while (ll && (n = nvmtl_guard_one_select(ll, &from))) { free(ll); ll = n; }
    return ll;
}
// The refusal the retry answers.
static int nvmtl_byte_union_refusal(const char *err) {
    return err && strstr(err, "violates its access-chain contract") && strstr(err, "a struct member index must be an OpConstant");
}
