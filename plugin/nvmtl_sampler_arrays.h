#pragma once
// An array<sampler, N> argument indexed by a value known only when the shader runs:
//     %p = getelementptr inbounds [4 x %"struct.metal::sampler"], ptr %q, i64 0, i64 %i, i32 0
//     %s = load ptr addrspace(2), ptr %p, align 8
//     %r = tail call { <4 x float>, i8 } @air.sample_texture_2d.v4f32(ptr addrspace(1) %t, ptr addrspace(2) %s, ...)
//     %x = extractvalue { <4 x float>, i8 } %r, 0
// Every sampler of the array is a descriptor of its own and the translator binds only constant indices, so it refuses the
// shader. The load becomes N loads with constant indices, each call that uses the sampler runs once per sampler (they
// only read), and %x is selected by the index. An index past the end, undefined in Metal, picks the last sampler. When the
// sampler is used any other way the module is left as it was. Samplers in argument buffers have their own path.
#include "nvmtl_air_builtins.h"

// Copies the %name at p into out; returns the character behind it, or NULL.
static const char *nvmtl_sa_name(const char *p, char *out, size_t cap) {
    if (*p != '%' || p[1] == '"') return NULL;
    const size_t n = 1 + strspn(p + 1, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._$-");
    if (n < 2 || n >= cap) return NULL;
    memcpy(out, p, n); out[n] = 0; return p + n;
}
// The line in [from, to) that defines `name`: a pointer behind "name = ", or NULL.
static const char *nvmtl_sa_def(const char *from, const char *to, const char *name) {
    const size_t n = strlen(name);
    for (const char *l = from; l && l < to; l = (l = memchr(l, '\n', (size_t)(to - l))) ? l + 1 : NULL)
        if (!strncmp(l, "  ", 2) && !strncmp(l + 2, name, n) && !strncmp(l + 2 + n, " = ", 3)) return l + n + 5;
    return NULL;
}
// The number of samplers when `name` is an array<sampler, N> argument on the define line, or 0.
static int nvmtl_sa_argument(const char *define, const char *name) {
    const char *end = define + strcspn(define, "\n"); const size_t n = strlen(name);
    for (const char *p = define; (p = strstr(p, "byval([")) && p < end; p += 7) {
        char *q; const long count = strtol(p + 7, &q, 10); const char *v = q;
        if (strncmp(v, " x ptr addrspace(2)])", 21) || count < 2 || count > 16) continue;
        v += 21; while (v < end && *v != '%' && *v != ',') v++;
        if (!strncmp(v, name, n) && (v[n] == ',' || v[n] == ')')) return (int)count;
    }
    return 0;
}
// The next use of `name` as a whole word in [p, to), or NULL.
static const char *nvmtl_sa_use(const char *p, const char *to, const char *name) {
    const size_t n = strlen(name);
    for (; (p = strstr(p, name)) && p < to; p += n) if (!strspn(p + n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._$-")) return p;
    return NULL;
}
typedef struct { char name[256], type[64]; int id, call; } nvmtl_sa_value;   // a sampler (call 0) or the result of call `call`
// %name = the k-th of %nvmtl.sa<id>.<call><tag><k>, chosen by the index of array use `id`.
static void nvmtl_sa_choose(nvmtl_ab_out *o, const char *name, const char *type, int id, int serial, int count) {
    for (int k = count - 2; k >= 0; k--) {
        char to[300], from[64];
        if (k) snprintf(to, sizeof to, "%%nvmtl.sa%d.s%d", serial, k); else snprintf(to, sizeof to, "%s", name);
        snprintf(from, sizeof from, "%%nvmtl.sa%d.%c%d", serial, k == count - 2 ? 'x' : 's', k + 1);
        nvmtl_ab_f(o, "  %s = select i1 %%nvmtl.sa%d.c%d, %s %%nvmtl.sa%d.x%d, %s %s\n", to, id, k, type, serial, k, type, from);
    }
}
// Element j of the struct type "{ A, B }" at t (up to end) into out.
static int nvmtl_sa_element(const char *t, const char *end, long j, char *out, size_t cap) {
    int depth = 0; const char *s = t + 2;
    for (const char *p = s; p < end; p++) {
        if (*p == '<' || *p == '[' || *p == '{') depth++;
        else if (*p == '>' || *p == ']' || (*p == '}' && depth)) depth--;
        else if (!depth && (*p == ',' || *p == '}')) {
            const size_t n = (size_t)(p - s) - (*p == '}');
            if (!j--) { if (n >= cap) return 0; memcpy(out, s, n); out[n] = 0; return 1; }
            s = p + 2;
        }
    }
    return 0;
}
// The rewritten module (malloc'd), or NULL when nothing needs it or a sampler is used in a way this does not know.
static char *nvmtl_sampler_arrays(const char *ll) {
    if (!ll || !strstr(ll, " x ptr addrspace(2)])")) return NULL;
    enum { MAX = 64 }; nvmtl_sa_value *v = calloc(MAX, sizeof *v); int nv = 0, counts[MAX * 4 + 1], serial = 0;
    nvmtl_ab_out o = { 0 }; const char *done = ll, *define = NULL; int bad = !v;
    for (const char *l = ll, *next; !bad && *l; l = next) {
        const char *eol = l + strcspn(l, "\n"); next = *eol ? eol + 1 : eol;
        if (!strncmp(l, "define ", 7)) { define = l; nv = 0; continue; }
        if (*l == '}') { define = NULL; continue; }
        if (!define || eol - l < 5) continue;
        // A use of a sampler or of a result that was split
        int u = 0; while (u < nv && !nvmtl_sa_use(l, eol, v[u].name)) u++;
        if (u < nv) {
            const nvmtl_sa_value w = v[u]; const int count = counts[w.id]; char result[256]; const char *p = nvmtl_sa_name(l + 2, result, sizeof result);
            for (int k = u + 1; k < nv; k++) bad |= nvmtl_sa_use(l, eol, v[k].name) != NULL;   // two at once
            if (bad || !p || strncmp(p, " = ", 3) || serial >= MAX * 4) { bad = 1; break; }
            p += 3; serial++; nvmtl_ab_put(&o, done, (size_t)(l - done)); done = next;
            if (!w.call) {
                const char *c = !strncmp(p, "tail call ", 10) ? p + 10 : !strncmp(p, "call ", 5) ? p + 5 : NULL, *at = c ? strstr(c, " @air.") : NULL, *use = nvmtl_sa_use(l, eol, w.name);
                const size_t n = strlen(w.name);
                if (!at || at > use || (use[n] != ',' && use[n] != ')') || nvmtl_sa_use(use + n, eol, w.name) || (size_t)(at - c) >= sizeof v->type || !strncmp(c, "void", 4) || (*c != '{' && memchr(c, ' ', (size_t)(at - c)) && *c != '<')) { bad = 1; break; }
                char type[sizeof v->type]; memcpy(type, c, (size_t)(at - c)); type[at - c] = 0;
                for (int k = 0; k < count; k++) {
                    nvmtl_ab_f(&o, "  %%nvmtl.sa%d.x%d = ", serial, k); nvmtl_ab_put(&o, p, (size_t)(use - p)); nvmtl_ab_f(&o, "%%nvmtl.sa%d.v%d", w.id, k);
                    nvmtl_ab_put(&o, use + n, (size_t)(eol - use - n)); nvmtl_ab_f(&o, "\n");
                }
                if (*c != '{') { nvmtl_sa_choose(&o, result, type, w.id, serial, count); continue; }
                if (nv == MAX || nvmtl_sa_use(define, l, result)) { bad = 1; break; }
                snprintf(v[nv].name, sizeof v->name, "%s", result); snprintf(v[nv].type, sizeof v->type, "%s", type); v[nv].id = w.id; v[nv++].call = serial;
            } else {
                char want[400], type[64], *e; const int n = snprintf(want, sizeof want, "extractvalue %s %s, ", w.type, w.name);
                if (n >= (int)sizeof want || strncmp(p, want, (size_t)n)) { bad = 1; break; }
                const long j = strtol(p + n, &e, 10);
                if (e != eol || !nvmtl_sa_element(w.type, w.type + strlen(w.type), j, type, sizeof type)) { bad = 1; break; }
                for (int k = 0; k < count; k++) nvmtl_ab_f(&o, "  %%nvmtl.sa%d.x%d = extractvalue %s %%nvmtl.sa%d.x%d, %ld\n", serial, k, w.type, w.call, k, j);
                nvmtl_sa_choose(&o, result, type, w.id, serial, count);
            }
            continue;
        }
        // The load of a sampler
        char value[256], pointer[256], base[256], arg[256], index[256]; const char *p = nvmtl_sa_name(l + 2, value, sizeof value);
        if (!p || strncmp(p, " = load ptr addrspace(2), ptr %", 31) || !nvmtl_sa_name(p + 30, pointer, sizeof pointer)) continue;
        const char *g = nvmtl_sa_def(define, l, pointer);
        if (!g || strncmp(g, "getelementptr ", 14)) continue;
        const char *end = g + strcspn(g, "\n"), *type = strchr(g, '['), *of = strstr(g, "], ptr %");
        if (!type || !of || type > of || of >= end || !(p = nvmtl_sa_name(of + 7, base, sizeof base)) || strncmp(p, ", i64 0, i64 %", 14)) continue;
        if (!(p = nvmtl_sa_name(p + 13, index, sizeof index)) || (p != end && strncmp(p, ", i32 0", 7))) continue;
        snprintf(arg, sizeof arg, "%s", base);
        const char *b = nvmtl_sa_def(define, l, base);   // a bitcast may sit in between
        if (b && (strncmp(b, "bitcast ptr %", 13) || !nvmtl_sa_name(b + 12, arg, sizeof arg))) continue;
        const int count = nvmtl_sa_argument(define, arg);
        if (!count || strtol(type + 1, NULL, 10) != count) continue;
        if (nv == MAX || serial >= MAX * 4 || nvmtl_sa_use(define, l, value)) { bad = 1; break; }
        serial++; nvmtl_ab_put(&o, done, (size_t)(l - done)); done = next;
        for (int k = 0; k < count; k++) {
            nvmtl_ab_f(&o, "  %%nvmtl.sa%d.p%d = getelementptr inbounds ", serial, k); nvmtl_ab_put(&o, type, (size_t)(of + 1 - type));
            nvmtl_ab_f(&o, ", ptr %s, i64 0, i64 %d%s\n  %%nvmtl.sa%d.v%d = load ptr addrspace(2), ptr %%nvmtl.sa%d.p%d, align 8\n", base, k, p == end ? "" : ", i32 0", serial, k, serial, k);
            if (k < count - 1) nvmtl_ab_f(&o, "  %%nvmtl.sa%d.c%d = icmp eq i64 %s, %d\n", serial, k, index, k);
        }
        counts[serial] = count; snprintf(v[nv].name, sizeof v->name, "%s", value); v[nv].id = serial; v[nv++].call = 0;
    }
    free(v);
    if (bad || !serial) { free(o.p); return NULL; }
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
