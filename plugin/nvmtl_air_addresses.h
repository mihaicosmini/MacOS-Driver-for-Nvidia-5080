#pragma once
// Buffer addresses as numbers. The translator turns `ptrtoint` of a buffer pointer into 0 and keeps the address only when
// the number goes straight back into a pointer. So the distance between two pointers was always 0, and an address a shader
// wrote to memory was 0. In an entry point, for a pointer that is a buffer argument plus an offset:
//   ptrtoint (gep %buffer, ...)      becomes ptrtoint %buffer plus the byte offset: distances and low bits come out right
//   store ptr (gep %buffer, ...)     was refused; it stores inttoptr (ptrtoint %buffer + offset), which is translated right
//   store i64 (ptrtoint pointer)     stores the pointer the same way
//   icmp ult ptr (less, greater)     was refused; it compares the numbers when both pointers come from the same buffer
// Other arithmetic on the absolute address still sees 0 for the start of the buffer.
#include "nvmtl_sampler_arrays.h"

// Where each value of the function at `define` is defined: a hash table built once per function, because a shader of
// tens of megabytes is searched thousands of times.
static _Thread_local struct { const char *define, **at; size_t size; } nvmtl_ad_index;
static size_t nvmtl_ad_hash(const char *s, size_t n) { size_t h = 1469598103934665603u; while (n--) h = (h ^ (unsigned char)*s++) * 1099511628211u; return h; }
static void nvmtl_ad_drop(void) { free(nvmtl_ad_index.at); nvmtl_ad_index.at = NULL; nvmtl_ad_index.define = NULL; nvmtl_ad_index.size = 0; }
static int nvmtl_ad_build(const char *define) {
    const char *end = strstr(define, "\n}"); size_t lines = 0, size = 64; if (!end) return 0;
    for (const char *l = define; l && l < end; l = (l = memchr(l, '\n', (size_t)(end - l))) ? l + 1 : NULL) lines++;
    while (size < lines * 2) size *= 2;
    nvmtl_ad_drop(); if (!(nvmtl_ad_index.at = calloc(size, sizeof *nvmtl_ad_index.at))) return 0;
    nvmtl_ad_index.define = define; nvmtl_ad_index.size = size;
    for (const char *l = define; l && l < end; l = (l = memchr(l, '\n', (size_t)(end - l))) ? l + 1 : NULL) {
        if (strncmp(l, "  %", 3)) continue;
        const size_t n = strcspn(l + 2, " \n"); if (strncmp(l + 2 + n, " = ", 3)) continue;
        size_t h = nvmtl_ad_hash(l + 2, n) & (size - 1); while (nvmtl_ad_index.at[h]) h = (h + 1) & (size - 1);
        nvmtl_ad_index.at[h] = l + 2;
    }
    return 1;
}
// The text behind "name = " when the function at `define` defines name before `to`, or NULL.
static const char *nvmtl_ad_def(const char *define, const char *to, const char *name) {
    if (nvmtl_ad_index.define != define && !nvmtl_ad_build(define)) return NULL;
    const size_t n = strlen(name);
    for (size_t h = nvmtl_ad_hash(name, n) & (nvmtl_ad_index.size - 1); nvmtl_ad_index.at[h]; h = (h + 1) & (nvmtl_ad_index.size - 1))
        if (!strncmp(nvmtl_ad_index.at[h], name, n) && nvmtl_ad_index.at[h][n] == ' ') return nvmtl_ad_index.at[h] < to ? nvmtl_ad_index.at[h] + n + 3 : NULL;
    return NULL;
}
// Bytes a type at *p occupies in an array, its alignment in *align; *p moves behind it. 0: a type this does not know.
static uint64_t nvmtl_ad_size(const char *ll, const char **p, uint64_t *align, int depth) {
    const char *s = *p; char *e; uint64_t n = 0; *align = 1;
    if (depth > 24) return 0;
    if (*s == 'i' && s[1] >= '0' && s[1] <= '9') { const long bits = strtol(s + 1, &e, 10); *p = e; if (bits != 1 && bits != 8 && bits != 16 && bits != 32 && bits != 64) return 0; return *align = bits < 8 ? 1 : (uint64_t)bits / 8; }
    if (!strncmp(s, "float", 5)) { *p = s + 5; return *align = 4; }
    if (!strncmp(s, "half", 4)) { *p = s + 4; return *align = 2; }
    if (!strncmp(s, "bfloat", 6)) { *p = s + 6; return *align = 2; }
    if (!strncmp(s, "ptr", 3)) { s += 3; if (!strncmp(s, " addrspace(", 11)) { if (!(s = strchr(s, ')'))) return 0; s++; } *p = s; return *align = 8; }
    if (*s == '[' || (*s == '<' && s[1] != '{')) {
        const long count = strtol(s + 1, &e, 10); uint64_t a, one; if (count < 0 || strncmp(e, " x ", 3)) return 0;
        const char *q = e + 3; if (!(one = nvmtl_ad_size(ll, &q, &a, depth + 1)) || (*q != ']' && *q != '>')) return 0;
        *p = q + 1; if (*s == '[') { *align = a; return one * (uint64_t)count; }
        n = one; while (n < one * (uint64_t)count) n *= 2;
        return *align = n;
    }
    if (*s == '{' || (*s == '<' && s[1] == '{')) {
        const int packed = *s == '<'; const char *q = s + 1 + packed; if (*q == ' ') q++;
        while (*q != '}') { uint64_t a, one = nvmtl_ad_size(ll, &q, &a, depth + 1); if (!one) return 0; if (packed) a = 1; if (a > *align) *align = a; n = (n + a - 1) / a * a + one; if (*q == ',') q += 2; else if (*q == ' ') q++; else if (*q != '}') return 0; }
        *p = q + 1 + packed; return (n + *align - 1) / *align * *align;
    }
    if (*s == '%') {
        const char *q = s[1] == '"' ? strchr(s + 2, '"') : s + 1 + strcspn(s + 1, ", \n*)]>}"); if (!q) return 0; if (s[1] == '"') q++;
        char key[512]; const int k = snprintf(key, sizeof key, "\n%.*s = type ", (int)(q - s), s); if (k >= (int)sizeof key) return 0;
        const char *def = strstr(ll, key); if (!def) return 0; def += k; *p = q; return nvmtl_ad_size(ll, &def, align, depth + 1);
    }
    return 0;
}
// The byte offset of member `want` of the struct type at s, *member = its type.
static int nvmtl_ad_member(const char *ll, const char *s, long want, uint64_t *offset, const char **member) {
    char key[512];
    if (*s == '%') { const char *q = s[1] == '"' ? strchr(s + 2, '"') : s + 1 + strcspn(s + 1, ", \n*)]>}"); if (!q) return 0; if (s[1] == '"') q++;
        const int k = snprintf(key, sizeof key, "\n%.*s = type ", (int)(q - s), s); const char *d = k < (int)sizeof key ? strstr(ll, key) : NULL; if (!d) return 0; s = d + k; }
    const int packed = *s == '<'; if (s[packed] != '{') return 0;
    const char *q = s + 1 + packed; uint64_t n = 0; if (*q == ' ') q++;
    while (*q != '}') { const char *at = q; uint64_t a, one = nvmtl_ad_size(ll, &q, &a, 0); if (!one) return 0; if (packed) a = 1; n = (n + a - 1) / a * a; if (!want--) { *offset = n; *member = at; return 1; } n += one; if (*q == ',') q += 2; else if (*q == ' ') q++; else if (*q != '}') return 0; }
    return 0;
}
typedef struct { nvmtl_ab_out code; int serial; } nvmtl_ad_emit;
// Adds the lines that compute the byte offset of one getelementptr (g behind "getelementptr ") to `sum`; the new sum in out.
static int nvmtl_ad_offset(const char *ll, const char *g, nvmtl_ad_emit *em, char *sum, size_t cap) {
    for (;;) { if (!strncmp(g, "inbounds ", 9)) g += 9; else if (!strncmp(g, "nuw ", 4)) g += 4; else if (!strncmp(g, "nusw ", 5)) g += 5; else break; }
    const char *type = g; uint64_t a, size = nvmtl_ad_size(ll, &g, &a, 0), fixed = 0; char base[256];
    if (!size || strncmp(g, ", ptr addrspace(", 16) || !(g = strchr(g + 16, ')')) || !(g = nvmtl_sa_name(g + 2, base, sizeof base))) return 0;
    size = (size + a - 1) / a * a;
    for (int first = 1; !strncmp(g, ", i", 3); first = 0) {
        char *e, index[256]; const long bits = strtol(g + 3, &e, 10); g = e + 1; int constant = 0; long long c = 0;
        if (*e != ' ' || (bits != 32 && bits != 64)) return 0;
        if (*g == '%') { if (!(g = nvmtl_sa_name(g, index, sizeof index))) return 0; } else { c = strtoll(g, &e, 10); if (e == g) return 0; g = e; constant = 1; }
        if (!first) {
            if (*type == '[' || (*type == '<' && type[1] != '{')) { type = strstr(type, " x ") + 3; const char *q = type; size = nvmtl_ad_size(ll, &q, &a, 0); if (!size) return 0; }
            else { uint64_t at; if (!constant || !nvmtl_ad_member(ll, type, (long)c, &at, &type)) return 0; fixed += at; continue; }
        }
        if (constant) { fixed += (uint64_t)c * size; continue; }
        const int k = em->serial++;
        if (bits == 32) { nvmtl_ab_f(&em->code, "  %%nvmtl.ad%d.w = sext i32 %s to i64\n", k, index); snprintf(index, sizeof index, "%%nvmtl.ad%d.w", k); }
        nvmtl_ab_f(&em->code, "  %%nvmtl.ad%d.m = mul i64 %s, %llu\n  %%nvmtl.ad%d.s = add i64 %s, %%nvmtl.ad%d.m\n", k, index, (unsigned long long)size, k, sum, k); snprintf(sum, cap, "%%nvmtl.ad%d.s", k);
    }
    if (*g && *g != '\n' && *g != ',') return 0;
    if (fixed) { const int k = em->serial++; nvmtl_ab_f(&em->code, "  %%nvmtl.ad%d.s = add i64 %s, %lld\n", k, sum, (long long)fixed); snprintf(sum, cap, "%%nvmtl.ad%d.s", k); }
    return 1;
}
// The address of `name` as an i64: ptrtoint of the buffer argument plus offsets, code in em, the value in out. Returns the
// number of getelementptrs in between, or -1 when the pointer does not come from a buffer argument that way.
static int nvmtl_ad_address(const char *ll, const char *define, const char *line, const char *name, int space, nvmtl_ad_emit *em, char *out, size_t cap) {
    const char *chain[16]; int n = 0; char at[256], tag[24]; snprintf(at, sizeof at, "%s", name); snprintf(tag, sizeof tag, "ptr addrspace(%d) ", space);
    for (int hops = 0; hops < 32; hops++) {
        const char *d = nvmtl_ad_def(define, line, at);
        if (!d) {   // an argument of this function, of the same address space
            const char *e = define + strcspn(define, "\n"), *u = nvmtl_sa_use(define, e, at); if (!u) return -1;
            const char *s = u; int depth = 0; while (s > define && !(depth == 0 && (*s == ',' || *s == '('))) { s--; if (*s == ')') depth++; else if (*s == '(' && depth) { depth--; if (s > define) s--; } }
            while (*s == ',' || *s == '(' || *s == ' ') s++;
            if (strncmp(s, tag, strlen(tag) - 1)) return -1;
            break;
        }
        const char *e = d + strcspn(d, "\n"), *b;
        if (!strncmp(d, "getelementptr ", 14)) { if (n == 16) return -1; chain[n++] = d + 14; } else if (strncmp(d, "bitcast ", 8)) return -1;
        b = strstr(d, tag); if (!b || b >= e || !nvmtl_sa_name(b + strlen(tag), at, sizeof at)) return -1;
    }
    const int k = em->serial++; nvmtl_ab_f(&em->code, "  %%nvmtl.ad%d.s = ptrtoint %s%s to i64\n", k, tag, at); snprintf(out, cap, "%%nvmtl.ad%d.s", k);
    for (int i = n - 1; i >= 0; i--) if (!nvmtl_ad_offset(ll, chain[i], em, out, cap)) return -1;
    return n;
}
// The entry points of the module: where the metadata names each ("!7 = !{ptr @name, ..."), read once.
typedef struct { const char **name; size_t n; int read; } nvmtl_ad_entries;
static int nvmtl_ad_entry(const char *ll, const char *define, nvmtl_ad_entries *all) {
    if (!all->read) {
        all->read = 1; const char *m = strstr(ll, "\n!"); size_t cap = 0;
        for (; m && (m = strstr(m, " = !{ptr @")); m += 10) {
            if (all->n == cap) { cap = cap ? cap * 2 : 16; void *q = realloc(all->name, cap * sizeof *all->name); if (!q) break; all->name = q; }
            all->name[all->n++] = m + 9;
        }
    }
    const char *at = strchr(define, '@'), *e = at ? strchr(at, '(') : NULL; if (!e) return 0;
    for (size_t i = 0; i < all->n; i++) if (!strncmp(all->name[i], at, (size_t)(e - at)) && all->name[i][e - at] == ',') return 1;
    return 0;
}
// The address space when d defines a sum of the number of one pointer to a buffer argument and other values, or 0.
static int nvmtl_ad_sum(const char *ll, const char *define, const char *line, const char *d) {
    for (int hops = 0; d && hops < 8; hops++) {
        char a[256], b[256]; int space = 0; const char *p = d, *next = NULL;
        if (strncmp(p, "add ", 4)) return 0;
        p += 4; if (!strncmp(p, "nuw ", 4)) p += 4; if (!strncmp(p, "nsw ", 4)) p += 4;
        if (strncmp(p, "i64 %", 5) || !(p = nvmtl_sa_name(p + 4, a, sizeof a)) || strncmp(p, ", ", 2)) return 0;
        if (!nvmtl_sa_name(p + 2, b, sizeof b)) *b = 0;
        for (int k = 0; k < 2; k++) {
            const char *x = k ? *b ? nvmtl_ad_def(define, line, b) : NULL : nvmtl_ad_def(define, line, a);
            if (!x) continue;
            if (!strncmp(x, "ptrtoint ptr addrspace(", 23)) {
                char name[256], out[300]; nvmtl_ad_emit em = { { 0 }, 0 }; const int s = x[23] - '0';
                if ((s != 1 && s != 2) || space || !nvmtl_sa_name(x + 26, name, sizeof name)) return 0;
                const int n = nvmtl_ad_address(ll, define, line, name, s, &em, out, sizeof out); free(em.code.p); if (n < 0) return 0;
                space = s;
            } else if (!strncmp(x, "add ", 4)) next = x;
        }
        if (space) return next ? 0 : space;
        d = next;
    }
    return 0;
}
// Pointers whose number is kept beside them (%nvmtl.at.<name>) from where they are defined, through loops and selects.
typedef struct { char (*name)[256]; int n, cap; } nvmtl_ad_set;
static int nvmtl_ad_find(const nvmtl_ad_set *s, const char *name) { for (int i = 0; i < s->n; i++) if (!strcmp(s->name[i], name)) return i; return -1; }
static int nvmtl_ad_push(nvmtl_ad_set *s, const char *name) {
    if (nvmtl_ad_find(s, name) >= 0) return 1;
    if (s->n == 256) return 0;
    if (s->n == s->cap) { const int c = s->cap ? s->cap * 2 : 16; void *q = realloc(s->name, (size_t)c * 256); if (!q) return 0; s->name = q; s->cap = c; }
    snprintf(s->name[s->n++], 256, "%s", name); return 1;
}
// The next pointer value "%x" or "null" of a phi or select at *p; 0 at the end, -1 for anything else.
static int nvmtl_ad_value(const char **p, int phi, char *out) {
    const char *s = *p;
    if (phi) { while (*s == ',' || *s == ' ') s++; if (*s != '[') return *s == '\n' || !*s || *s == '!' ? 0 : -1; s += 2; }
    else { s = strstr(s, "ptr addrspace("); if (!s || memchr(*p, '\n', (size_t)(s - *p))) return 0; if (!(s = strchr(s, ')'))) return -1; s += 2; }
    if (!strncmp(s, "null", 4)) { strcpy(out, "null"); s += 4; } else if (!(s = nvmtl_sa_name(s, out, 256))) return -1;
    if (phi) { if (!(s = strchr(s, ']'))) return -1; s++; }
    *p = s; return 1;
}
// Adds `name` and every pointer it is made of to the set. 0 when one of them does not come from a buffer argument.
static int nvmtl_ad_closure(const char *ll, const char *define, const char *end, const char *name, int space, nvmtl_ad_set *set) {
    int at = set->n; if (!nvmtl_ad_push(set, name)) return 0;
    for (; at < set->n; at++) {
        char here[256], value[256], tag[24]; snprintf(here, sizeof here, "%s", set->name[at]); snprintf(tag, sizeof tag, "ptr addrspace(%d) ", space);
        const char *d = nvmtl_ad_def(define, end, here), *p; int r;
        if (!d) { char out[300]; nvmtl_ad_emit em = { { 0 }, 0 }; r = nvmtl_ad_address(ll, define, end, here, space, &em, out, sizeof out); free(em.code.p); if (r) return 0; continue; }
        if (!strncmp(d, "phi ", 4) || !strncmp(d, "select i1 ", 10)) {
            const int phi = *d == 'p'; if (phi && strncmp(d + 4, tag, strlen(tag))) return 0;
            for (p = phi ? d + 4 + strlen(tag) : d; (r = nvmtl_ad_value(&p, phi, value)) > 0; ) if (strcmp(value, "null") && !nvmtl_ad_push(set, value)) return 0;
            if (r < 0) return 0;
        } else if (!strncmp(d, "getelementptr ", 14) || !strncmp(d, "bitcast ", 8)) {
            const char *e = d + strcspn(d, "\n"), *b = strstr(d, tag); if (!b || b >= e || !nvmtl_sa_name(b + strlen(tag), value, sizeof value) || !nvmtl_ad_push(set, value)) return 0;
            if (*d == 'g') { char sum[300] = "0"; nvmtl_ad_emit em = { { 0 }, 0 }; r = nvmtl_ad_offset(ll, d + 14, &em, sum, sizeof sum); free(em.code.p); if (!r) return 0; }
        } else return 0;
    }
    return 1;
}
#define NVMTL_AT(name) (name) + 1   // "%x" -> "%nvmtl.at.x"
// The line that keeps the number of the pointer defined by d.
static void nvmtl_ad_keep(const char *ll, const char *name, const char *d, nvmtl_ad_emit *em) {
    char value[256]; const char *p; int first = 1;
    if (!strncmp(d, "phi ", 4)) {
        nvmtl_ab_f(&em->code, "  %%nvmtl.at.%s = phi i64 ", NVMTL_AT(name));
        for (p = strchr(d, '['); nvmtl_ad_value(&p, 1, value) > 0; first = 0) {
            const char *b = p; while (*b != '%' || b[-1] != ' ' || b[-2] != ',') b--;   // "[ %value, %block ]"
            nvmtl_ab_f(&em->code, strcmp(value, "null") ? "%s[ %%nvmtl.at.%s, " : "%s[ 0%.0s, ", first ? "" : ", ", NVMTL_AT(value)); nvmtl_ab_put(&em->code, b, (size_t)(p - b));
        }
        nvmtl_ab_f(&em->code, "\n");
    } else if (!strncmp(d, "select ", 7)) {
        nvmtl_ab_f(&em->code, "  %%nvmtl.at.%s = ", NVMTL_AT(name)); nvmtl_ab_put(&em->code, d, strcspn(d, ","));
        for (p = d; nvmtl_ad_value(&p, 0, value) > 0; ) nvmtl_ab_f(&em->code, strcmp(value, "null") ? ", i64 %%nvmtl.at.%s" : ", i64 0%.0s", NVMTL_AT(value));
        nvmtl_ab_f(&em->code, "\n");
    } else {
        char sum[300]; const char *b = strstr(d, "ptr addrspace("); b = strchr(b, ')') + 2; nvmtl_sa_name(b, value, sizeof value); snprintf(sum, sizeof sum, "%%nvmtl.at.%s", NVMTL_AT(value));
        if (*d == 'g') nvmtl_ad_offset(ll, d + 14, em, sum, sizeof sum);
        nvmtl_ab_f(&em->code, "  %%nvmtl.at.%s = add i64 %s, 0\n", NVMTL_AT(name), sum);
    }
}
// "%n = ptrtoint ptr addrspace(S) %name to i64" at l: fills number and name, returns S, or 0.
static int nvmtl_ad_number(const char *l, char *number, char *name) {
    const char *p = nvmtl_sa_name(l + 2, number, 256); if (!p || strncmp(p, " = ptrtoint ptr addrspace(", 26)) return 0;
    const int space = p[26] - '0'; if ((space != 1 && space != 2) || strncmp(p + 27, ") ", 2) || !(p = nvmtl_sa_name(p + 29, name, 256)) || strncmp(p, " to i64", 7)) return 0;
    return space;
}
// The next "icmp <less or greater> ptr" at or behind p, or NULL.
static const char *nvmtl_ad_next_order(const char *p) {
    for (; (p = strstr(p, " = icmp ")); p += 8) if ((p[8] == 'u' || p[8] == 's') && !strncmp(p + 11, " ptr addrspace(", 15)) return p;
    return NULL;
}
// "%c = icmp <less or greater> ptr addrspace(S) %a, %b" at l: fills the names and the space, returns the text behind "ptr".
static const char *nvmtl_ad_compare(const char *l, char *number, char *a, char *b, int *space) {
    const char *p = nvmtl_sa_name(l + 2, number, 256); if (!p || strncmp(p, " = icmp ", 8)) return NULL;
    const char *at = p + 8; if ((*at != 'u' && *at != 's') || (at[1] != 'g' && at[1] != 'l') || strncmp(at + 3, " ptr addrspace(", 15)) return NULL;
    *space = at[18] - '0'; if ((*space != 1 && *space != 2) || strncmp(at + 19, ") ", 2)) return NULL;
    if (!(p = nvmtl_sa_name(at + 21, a, 256)) || strncmp(p, ", ", 2) || !nvmtl_sa_name(p + 2, b, 256)) return NULL;
    return at;
}
// 1 when all pointers of the set lead to one argument: their order means something.
static int nvmtl_ad_one_buffer(const char *define, const char *end, const nvmtl_ad_set *s) {
    int roots = 0; for (int i = 0; i < s->n; i++) roots += nvmtl_ad_def(define, end, s->name[i]) == NULL; return roots == 1;
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_air_addresses(const char *ll) {
    if (!ll || (!strstr(ll, " = ptrtoint ptr addrspace(") && !strstr(ll, "  store ptr addrspace(") && !strstr(ll, " = icmp u"))) return NULL;
    nvmtl_ab_out o = { 0 }; const char *done = ll, *define = NULL; int serial = 0, made = 0, label = 0; nvmtl_ad_set kept = { 0 }; nvmtl_ad_entries entries = { 0 };
    const char *stop = ll; const char *const last = ll + strlen(ll), *number_at = NULL, *store_at = NULL, *order_at = NULL;
    for (const char *l = ll, *next; *l; l = next) {
        const char *eol = l + strcspn(l, "\n"); next = *eol ? eol + 1 : eol; char name[256], number[256], sum[300];
        nvmtl_ad_emit em = { { 0 }, serial };
        if (!strncmp(l, "define ", 7)) {
            const char *end = strstr(l, "\n}"); define = NULL; kept.n = 0; if (!end) break;
            // Looked up only for a function with something to rewrite: the lookup reads the whole module
            if (number_at < l) number_at = strstr(l, " = ptrtoint ptr addrspace(");
            if (store_at < l) store_at = strstr(l, "  store ptr addrspace(");
            if (order_at < l) order_at = nvmtl_ad_next_order(l);
            if (!number_at) number_at = last;
            if (!order_at) order_at = last;
            if (!store_at) store_at = last;
            if ((number_at > end && store_at > end && order_at > end) || !nvmtl_ad_entry(ll, l, &entries)) { next = end + 1; continue; }
            define = l; stop = end; nvmtl_ad_drop();
            for (const char *s = l; (s = strstr(s, " = ptrtoint ptr addrspace(")) && s < end; s++) {
                const char *b = s; while (b[-1] != '\n') b--;
                const int space = nvmtl_ad_number(b, number, name), before = kept.n;
                if (space && nvmtl_ad_find(&kept, name) < 0 && nvmtl_ad_def(define, end, name) && !nvmtl_ad_closure(ll, define, end, name, space, &kept)) kept.n = before;
            }
            for (const char *s = l; (s = nvmtl_ad_next_order(s)) && s < end; s++) {
                const char *b = s; while (b[-1] != '\n') b--;
                char x[256], y[256]; int space; if (!nvmtl_ad_compare(b, number, x, y, &space)) continue;
                nvmtl_ad_set one = { 0 };
                if (nvmtl_ad_closure(ll, define, end, x, space, &one) && nvmtl_ad_closure(ll, define, end, y, space, &one) && nvmtl_ad_one_buffer(define, end, &one)) {
                    const int before = kept.n; int good = 1; for (int i = 0; i < one.n && good; i++) good = nvmtl_ad_push(&kept, one.name[i]);
                    if (!good) kept.n = before;
                }
                free(one.name);
            }
            label = kept.n > 0; continue;
        }
        if (*l == '}') { define = NULL; continue; }
        if (!define) continue;
        if (label && !strncmp(l, "  ", 2)) {   // the first line of the function: the arguments
            for (int i = 0; i < kept.n; i++) {
                if (nvmtl_ad_def(define, stop, kept.name[i])) continue;
                const char *u = nvmtl_sa_use(define, define + strcspn(define, "\n"), kept.name[i]); while (strncmp(u, "ptr addrspace(", 14)) u--;
                nvmtl_ab_f(&em.code, "  %%nvmtl.at.%s = ptrtoint ptr addrspace(%c) %s to i64\n", NVMTL_AT(kept.name[i]), u[14], kept.name[i]);
            }
            nvmtl_ab_put(&o, done, (size_t)(l - done)); done = l; nvmtl_ab_put(&o, em.code.p, em.code.n); free(em.code.p); em.code = (nvmtl_ab_out){ 0 }; made++; label = 0;
        }
        if (strncmp(l, "  ", 2)) continue;
        const char *p;
        if (!strncmp(l, "  store ", 8)) {
            const char *to; int space, n; p = l + 8;
            if (!strncmp(p, "i64 %", 5)) {   // the number of a pointer: store the pointer
                if (!(to = nvmtl_sa_name(p + 4, number, sizeof number)) || strncmp(to, ", ptr addrspace(1) ", 19)) continue;
                const char *d = nvmtl_ad_def(define, l, number);
                if ((space = nvmtl_ad_sum(ll, define, l, d))) {   // the number of a pointer plus something
                    nvmtl_ab_put(&o, done, (size_t)(l - done)); done = next; made++;
                    nvmtl_ab_f(&o, "  %%nvmtl.ad%d.p = inttoptr i64 %s to ptr addrspace(1)\n  store ptr addrspace(1) %%nvmtl.ad%d.p", serial, number, serial); serial++;
                    nvmtl_ab_put(&o, to, (size_t)(next - to)); continue;
                }
                if (!d || strncmp(d, "ptrtoint ptr addrspace(", 23)) continue;
                space = d[23] - '0'; if ((space != 1 && space != 2) || strncmp(d + 24, ") ", 2) || !nvmtl_sa_name(d + 26, name, sizeof name)) continue;
            } else {
                if (strncmp(p, "ptr addrspace(", 14)) continue;
                space = p[14] - '0'; if ((space != 1 && space != 2) || strncmp(p + 15, ") ", 2) || !(to = nvmtl_sa_name(p + 17, name, sizeof name)) || strncmp(to, ", ptr addrspace(1) ", 19)) continue;
            }
            n = nvmtl_ad_address(ll, define, l, name, space, &em, sum, sizeof sum);
            if (n < 0 || em.code.bad || (!n && *p == 'p')) { free(em.code.p); continue; }
            nvmtl_ab_put(&o, done, (size_t)(l - done)); done = next; made++;
            if (n) { nvmtl_ab_put(&o, em.code.p, em.code.n); nvmtl_ab_f(&o, "  %%nvmtl.ad%d.p = inttoptr i64 %s to ptr addrspace(1)\n", em.serial, sum); snprintf(name, sizeof name, "%%nvmtl.ad%d.p", em.serial++); space = 1; }
            nvmtl_ab_f(&o, "  store ptr addrspace(%d) %s", space, name); nvmtl_ab_put(&o, to, (size_t)(next - to));
            free(em.code.p); serial = em.serial; continue;
        }
        if (!kept.n || !(p = nvmtl_sa_name(l + 2, number, sizeof number)) || strncmp(p, " = ", 3)) continue;
        if (nvmtl_ad_number(l, number, name) && nvmtl_ad_find(&kept, name) >= 0 && nvmtl_ad_def(define, stop, name)) {
            nvmtl_ab_put(&o, done, (size_t)(l - done)); done = next; nvmtl_ab_f(&o, "  %s = add i64 %%nvmtl.at.%s, 0\n", number, NVMTL_AT(name)); made++;
        } else if (!strncmp(p, " = icmp ", 8)) {
            char x[256], y[256]; int space; const char *at = nvmtl_ad_compare(l, number, x, y, &space);
            if (!at || nvmtl_ad_find(&kept, x) < 0 || nvmtl_ad_find(&kept, y) < 0) continue;
            nvmtl_ad_set one = { 0 }; const char *end = stop;
            const int good = nvmtl_ad_closure(ll, define, end, x, space, &one) && nvmtl_ad_closure(ll, define, end, y, space, &one) && nvmtl_ad_one_buffer(define, end, &one); free(one.name);
            if (!good) continue;
            nvmtl_ab_put(&o, done, (size_t)(l - done)); done = next; made++;
            // signed: the numbers count from 0, so a pointer before the start of the buffer is negative
            nvmtl_ab_f(&o, "  %s = icmp s%.2s i64 %%nvmtl.at.%s, ", number, at + 1, NVMTL_AT(x)); nvmtl_ab_f(&o, "%%nvmtl.at.%s\n", NVMTL_AT(y));
        } else if (nvmtl_ad_find(&kept, number) >= 0) {
            nvmtl_ab_put(&o, done, (size_t)(next - done)); done = next; nvmtl_ad_keep(ll, number, p + 3, &em);
            nvmtl_ab_put(&o, em.code.p, em.code.n); o.bad |= em.code.bad; free(em.code.p); serial = em.serial; made++;
        }
    }
    free(kept.name); free(entries.name); nvmtl_ad_drop();
    if (!made || o.bad) { free(o.p); return NULL; }
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
