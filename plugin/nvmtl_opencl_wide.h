#pragma once
// OpenCL has vectors of 8 and 16, Metal has none above 4, and the translator refused a kernel that stored one it had loaded
// ("owned Store violates its pointer-pointee and value-type contract"). In memory such a vector is two or four vectors of
// four, so that is how it is loaded and stored now, and how the types of buffers, local arrays and variables name it.
// Vectors of 8 and 16 between the loads and the stores stay as they are.
#include "nvmtl_opencl_calls.h"

static int nvmtl_ow_type(const char *p, const char *e, int *lanes, char elem[8]) {   // the length of "<8 x T>" or "<16 x T>" at `p`, or 0
    int used = 0;
    if (e - p < 9 || (!nvmtl_oc_starts(p, "<8 x ") && !nvmtl_oc_starts(p, "<16 x ")) || sscanf(p, "<%d x %7[a-z0-9]>%n", lanes, elem, &used) != 2 || !used || p + used > e) return 0;
    static const char *const known[] = { "i8", "i16", "i32", "i64", "half", "float" };
    for (int k = 0; k < 6; k++) if (!strcmp(elem, known[k])) return used;
    return 0;
}
static int nvmtl_ow_bytes(const char *elem) { return !strcmp(elem, "i8") ? 1 : !strcmp(elem, "i16") || !strcmp(elem, "half") ? 2 : !strcmp(elem, "i64") ? 8 : 4; }
// `l`..`e` with every wide vector type between `from` and `to` named by its parts: vectors of four, or single elements.
static int nvmtl_ow_types(nvmtl_ab_out *o, const char *l, const char *e, const char *from, const char *to, int single) {
    const char *done = l; int lanes, n; char elem[8];
    for (const char *p = from; p < to; p++) if (*p == '<' && (n = nvmtl_ow_type(p, to, &lanes, elem))) {
        nvmtl_ab_put(o, done, (size_t)(p - done)); done = p + n;
        if (single) nvmtl_ab_f(o, "[%d x %s]", lanes, elem); else nvmtl_ab_f(o, "[%d x <4 x %s>]", lanes / 4, elem);
    }
    if (done == l) return 0;
    nvmtl_ab_put(o, done, (size_t)(e - done)); nvmtl_ab_put(o, "\n", 1); return 1;
}
static const char *nvmtl_ow_comma(const char *p, const char *e) {   // the next comma that is not inside a type or a constant
    for (int depth = 0; p < e; p++) {
        if (*p == '(' || *p == '<' || *p == '[' || *p == '{') depth++; else if (*p == ')' || *p == '>' || *p == ']' || *p == '}') depth--;
        else if (*p == ',' && !depth) return p;
    }
    return NULL;
}
// A load or a store. `ty` is at the type, `rest` after it. 0 when it is not as expected.
static int nvmtl_ow_access(nvmtl_ab_out *o, const char *l, const char *e, const char *ty, int k) {
    int lanes, align = 0; char elem[8]; const int n = nvmtl_ow_type(ty, e, &lanes, elem), store = nvmtl_oc_starts(l, "  store "); if (!n) return 0;
    const int volatile_ = nvmtl_oc_find(l, ty, " volatile ") != NULL, parts = lanes / 4, whole = nvmtl_ow_bytes(elem) * 4;
    const char *value = ty + n + 1, *c = store ? nvmtl_ow_comma(value, e) : ty + n; if (!c || *c != ',') return 0;
    const char *ptr = c + 2, *end = nvmtl_ow_comma(ptr, e), *a = nvmtl_oc_find(ptr, e, ", align "); if (!end || !a || !nvmtl_oc_starts(ptr, "ptr") || sscanf(a, ", align %d", &align) != 1) return 0;
    if (align > whole) align = whole;
    const int pn = (int)(end - ptr); const char *how = volatile_ ? "volatile " : "";
    for (int i = 0; i < parts; i++) {
        if (i) { nvmtl_ab_f(o, "  %%nvmtl.wide%d.p%d = getelementptr inbounds <4 x %s>, ", k, i, elem); nvmtl_ab_put(o, ptr, (size_t)pn); nvmtl_ab_f(o, ", i64 %d\n", i); }
        if (store) {
            nvmtl_ab_f(o, "  %%nvmtl.wide%d.v%d = shufflevector <%d x %s> ", k, i, lanes, elem); nvmtl_ab_put(o, value, (size_t)(c - value));
            nvmtl_ab_f(o, ", <%d x %s> poison, <4 x i32> <i32 %d, i32 %d, i32 %d, i32 %d>\n  store %s<4 x %s> %%nvmtl.wide%d.v%d, ", lanes, elem, i * 4, i * 4 + 1, i * 4 + 2, i * 4 + 3, how, elem, k, i);
        } else nvmtl_ab_f(o, "  %%nvmtl.wide%d.v%d = load %s<4 x %s>, ", k, i, how, elem);
        if (i) { const char *sp = ptr; while (sp < end && !nvmtl_oc_starts(sp, " %") && !nvmtl_oc_starts(sp, " @") && !nvmtl_oc_starts(sp, " getelementptr ")) sp++; nvmtl_ab_put(o, ptr, (size_t)(sp - ptr)); nvmtl_ab_f(o, " %%nvmtl.wide%d.p%d", k, i); }
        else nvmtl_ab_put(o, ptr, (size_t)pn);
        nvmtl_ab_f(o, ", align %d\n", align);
    }
    if (store) return 1;
    const char *is = nvmtl_oc_find(l, e, " = "); char pair[2][32];
    for (int w = 4, v = parts, level = 0; v > 1; w *= 2, v /= 2, level++) for (int i = 0; i < v; i += 2) {
        for (int s = 0; s < 2; s++) snprintf(pair[s], sizeof pair[s], "%%nvmtl.wide%d.%c%d", k, "vw"[level], i + s);
        if (v == 2) nvmtl_ab_put(o, l, (size_t)(is - l)); else nvmtl_ab_f(o, "  %%nvmtl.wide%d.w%d", k, i / 2);
        nvmtl_ab_f(o, " = shufflevector <%d x %s> %s, <%d x %s> %s, <%d x i32> <", w, elem, pair[0], w, elem, pair[1], w * 2);
        for (int x = 0; x < w * 2; x++) nvmtl_ab_f(o, "%si32 %d", x ? ", " : "", x);
        nvmtl_ab_f(o, ">\n");
    }
    return 1;
}
// How the address of an element names the type it counts in: `t`..`c`, with the indices after it up to `e`.
static int nvmtl_ow_single(const char *t, const char *c, const char *e) {   // an index into the vector itself needs single elements
    int indices = -1, arrays = 0;
    for (const char *q = c; q; q = nvmtl_ow_comma(q + 1, e)) indices++;
    for (const char *q = t; q < c; q++) arrays += *q == '[';
    return indices > arrays + 1;
}
// The same for the addresses that are constants, "getelementptr inbounds ([16 x <8 x i32>], ptr addrspace(3) @l, i64 0, i64 8)".
static char *nvmtl_ow_constants(char *ll) {
    nvmtl_ab_out o = { 0 }; const char *done = ll;
    for (const char *p = ll; (p = strstr(p, "getelementptr ")); p++) {
        const char *t = p + 14; while ((*t >= 'a' && *t <= 'z') || *t == ' ') t++;
        if (*t != '(') continue;
        const char *e = ++t; int depth = 1; for (; *e && *e != '\n'; e++) { depth += *e == '(' ? 1 : *e == ')' ? -1 : 0; if (!depth) break; }
        const char *c = depth ? NULL : nvmtl_ow_comma(t, e); nvmtl_ab_out type = { 0 };
        if (!c || !nvmtl_ow_types(&type, t, c, t, c, nvmtl_ow_single(t, c, e))) { free(type.p); continue; }
        nvmtl_ab_put(&o, done, (size_t)(t - done)); if (type.p) nvmtl_ab_put(&o, type.p, type.n - 1); o.bad |= type.bad; free(type.p); done = c;   // without the line's end
    }
    if (done == ll) return ll;
    nvmtl_ab_put(&o, done, strlen(done)); free(ll);
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
// The rewritten module (malloc'd), or NULL when it is not an OpenCL kernel or has no such vector in memory.
static char *nvmtl_opencl_wide(const char *ll) {
    if (!ll || !strstr(ll, "\ndefine void @__entry_") || (!strstr(ll, "<8 x ") && !strstr(ll, "<16 x "))) return NULL;
    nvmtl_ab_out o = { 0 }; const char *done = ll; int k = 0;
    for (const char *l = ll, *e; *l; l = *e ? e + 1 : e) {
        e = nvmtl_oc_eol(l); nvmtl_ab_out line = { 0 }; const char *at; int put = 0;
        if (*l == '@') {   // a local array: no value to start with
            const char *g = nvmtl_oc_find(l, e, " global "), *z = g ? nvmtl_oc_find(g, e, " undef") : NULL; if (!z && g) z = nvmtl_oc_find(g, e, " poison"); if (!z && g) z = nvmtl_oc_find(g, e, " zeroinitializer");
            if (z) put = nvmtl_ow_types(&line, l, e, g, z, 0);
        } else if (*l == ' ') {
            if ((at = nvmtl_oc_find(l, e, " = load "))) { const char *t = nvmtl_oc_find(at, e, "<"); if (t && (t == at + 8 || t == at + 17)) put = nvmtl_ow_access(&line, l, e, t, k++); }
            else if (nvmtl_oc_starts(l, "  store ")) { const char *t = nvmtl_oc_find(l, e, "<"); if (t && (t == l + 8 || t == l + 17)) put = nvmtl_ow_access(&line, l, e, t, k++); }
            else if ((at = nvmtl_oc_find(l, e, " = alloca "))) put = nvmtl_ow_types(&line, l, e, at, e, 0);
            else if ((at = nvmtl_oc_find(l, e, " = getelementptr "))) {
                const char *t = at + 17, *c = nvmtl_ow_comma(t, e); if (c) put = nvmtl_ow_types(&line, l, e, t, c, nvmtl_ow_single(t, c, e));
            }
        }
        if (!put) { free(line.p); continue; }
        nvmtl_ab_put(&o, done, (size_t)(l - done)); nvmtl_ab_put(&o, line.p, line.n); o.bad |= line.bad; free(line.p); done = *e ? e + 1 : e;
    }
    if (done == ll) return NULL;
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    return nvmtl_ow_constants(o.p);
}
