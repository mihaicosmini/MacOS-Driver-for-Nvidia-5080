#pragma once
// Loads and stores of vectors at an element offset, which the translator does not know and refuses the whole shader for:
// air.vload, air.vstore, and the forms with _half, which keep half in memory and float in registers. Metal source reaches them
// through __metal_vload_half and its relatives; shaders made from OpenCL C (Boris FX Continuum) do.
//
// Element k of vector `offset` is p[offset * lanes + k]. The aligned forms (vloada_half, vstorea_half) place a vector of
// three every four elements. The call is replaced where it stands, one element at a time: memory needs the alignment of
// one element only, and the pointer does not cross a function.
// _rte is fptrunc. _rtz, _rtp and _rtn round in integers, in @nvmtl.half_rtz and so on.
#include "nvmtl_air_builtins.h"

typedef struct { int store, half, lanes, stride, space, size; char mode; char elem[8]; const char *args; } nvmtl_vm_call;   // mode 'e', 'z', 'p' or 'n'
// Reads the name at `p`, which is at "@air.v". `args` is its "(".
static int nvmtl_vm_parse(const char *p, nvmtl_vm_call *c) {
    static const char *const SPACE[] = { "private.", "global.", "constant.", "local." };
    static const struct { const char *air, *ir; int size; } TYPE[] = { { "f32(", "float", 4 }, { "f16(", "half", 2 }, { "i8(", "i8", 1 }, { "i16(", "i16", 2 }, { "i32(", "i32", 4 }, { "i64(", "i64", 8 } };
    int aligned = 0, k = 0; memset(c, 0, sizeof *c); c->mode = 'e'; c->lanes = 1;
    if (!strncmp(p, "@air.vload", 10)) p += 10; else if (!strncmp(p, "@air.vstore", 11)) { p += 11; c->store = 1; } else return 0;
    if (!strncmp(p, "a_half", 6)) { aligned = 1; p++; }
    if (!strncmp(p, "_half", 5)) { c->half = 1; p += 5; }
    if (*p++ != '.') return 0;
    while (k < 4 && strncmp(p, SPACE[k], strlen(SPACE[k]))) k++;
    if (k == 4 || (k == 2 && c->store)) return 0;
    c->space = k; p += strlen(SPACE[k]);
    if (c->store && c->half) { if (strncmp(p, "rt", 2) || !p[2] || !strchr("ezpn", p[2]) || p[3] != '.') return 0; c->mode = p[2]; p += 4; }
    if (*p == 'v') { char *e; c->lanes = (int)strtol(p + 1, &e, 10); p = e; if (c->lanes != 2 && c->lanes != 3 && c->lanes != 4 && c->lanes != 8 && c->lanes != 16) return 0; }
    for (k = 0; k < 6 && strncmp(p, TYPE[k].air, strlen(TYPE[k].air)); k++) {}
    if (k == 6 || (c->half && k)) return 0;
    snprintf(c->elem, sizeof c->elem, "%s", TYPE[k].ir); c->size = c->half ? 2 : TYPE[k].size;
    c->stride = aligned && c->lanes == 3 ? 4 : c->lanes; c->args = p + strlen(TYPE[k].air) - 1; return 1;
}
// The operands between the parenthesis at `p` and its end, types and all. Returns what follows, or NULL.
static const char *nvmtl_vm_args(const char *p, const char **a, int *n, int want) {
    int depth = 0, k = 0; const char *from = p + 1;
    for (; *p && *p != '\n'; p++) {
        if (strchr("(<[{", *p)) depth++;
        const int last = *p == ')' && depth == 1;
        if (last || (*p == ',' && depth == 1)) {
            if (k == want) return NULL;
            while (*from == ' ') from++;
            a[k] = from; n[k++] = (int)(p - from); from = p + 1;
            if (last) return k == want ? p + 1 : NULL;
        }
        if (strchr(")>]}", *p)) depth--;
    }
    return NULL;
}
// The operand without its type and attributes: for a pointer "%p", "@g" or a constant expression, for the rest what follows the type.
static int nvmtl_vm_value(const char **a, int *n, const char *type) {
    const char *p = *a, *e = p + *n; const size_t t = strlen(type);
    if (strncmp(p, type, t) || p[t] != ' ') return 0;
    p += t + 1;
    if (!strcmp(type, "ptr")) {
        const char *g = p; while (g < e && strncmp(g, "getelementptr ", 14)) g++;
        if (g < e) p = g; else { p = e; while (p > *a && p[-1] != ' ') p--; }
    } else if (e - p > 8 && !strncmp(p, "noundef ", 8)) p += 8;
    if (p >= e) return 0;
    *n = (int)(e - p); *a = p; return 1;
}
#define NVMTL_VM_PUT(o, t) nvmtl_ab_put(o, t, sizeof(t) - 1)
static void nvmtl_vm_rounding(nvmtl_ab_out *o, char mode) {
    nvmtl_ab_f(o, "define internal i16 @nvmtl.half_rt%c(float %%x) {\n", mode);
    NVMTL_VM_PUT(o, "  %u = bitcast float %x to i32\n  %m = and i32 %u, 2147483647\n  %sw = lshr i32 %u, 16\n  %s = and i32 %sw, 32768\n"
        "  %nr = add i32 %m, -939524096\n  %nh = lshr i32 %nr, 13\n  %nl = and i32 %m, 8191\n"                                          // a normal half, and the bits it loses
        "  %fr = and i32 %m, 8388607\n  %fi = or i32 %fr, 8388608\n  %ex = lshr i32 %m, 23\n  %sr = sub i32 126, %ex\n  %sh = and i32 %sr, 31\n"
        "  %dh = lshr i32 %fi, %sh\n  %db = shl i32 %dh, %sh\n  %dl = xor i32 %fi, %db\n"                                              // a denormal one
        "  %small = icmp ult i32 %m, 947912704\n  %h0 = select i1 %small, i32 %dh, i32 %nh\n  %l0 = select i1 %small, i32 %dl, i32 %nl\n"
        "  %tiny = icmp ult i32 %m, 864026624\n  %h1 = select i1 %tiny, i32 0, i32 %h0\n  %l1 = select i1 %tiny, i32 %m, i32 %l0\n"    // below the least half
        "  %big = icmp ugt i32 %m, 1199570943\n  %h2 = select i1 %big, i32 31743, i32 %h1\n  %l2 = select i1 %big, i32 1, i32 %l1\n"); // from 65536
    nvmtl_ab_f(o, "  %%away = icmp %s i32 %%s, %d\n", mode == 'n' ? "ne" : "eq", mode == 'z' ? 1 : 0);
    nvmtl_ab_f(o, "  %%lost = icmp ne i32 %%l2, 0\n  %%up = and i1 %%away, %%lost\n  %%one = zext i1 %%up to i32\n  %%h3 = add i32 %%h2, %%one\n");
    NVMTL_VM_PUT(o, "  %inf = icmp eq i32 %m, 2139095040\n  %h4 = select i1 %inf, i32 31744, i32 %h3\n  %nan = icmp ugt i32 %m, 2139095040\n  %h5 = select i1 %nan, i32 32256, i32 %h4\n"
        "  %r = or i32 %h5, %s\n  %t = trunc i32 %r to i16\n  ret i16 %t\n}\n");
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_vector_memory(const char *ll) {
    nvmtl_ab_out o = { 0 }, defs = { 0 }; const char *done = ll; int id = 0, round[3] = { 0 };
    if (!ll) return NULL;
    for (const char *p = ll; (p = strstr(p, "@air.v")); p += 6) {
        nvmtl_vm_call c; const char *l = p, *a[3], *name = NULL; int n[3], name_n = 0; char type[24], as[24];
        if (!nvmtl_vm_parse(p, &c)) continue;
        while (l > ll && l[-1] != '\n') l--;
        if (!strncmp(l, "declare ", 8)) continue;   // it is left: a declaration nothing calls is harmless, and a call that could not be read needs it
        const char *rest = nvmtl_vm_args(c.args, a, n, c.store ? 3 : 2); if (!rest) continue;
        if (c.lanes == 1) snprintf(type, sizeof type, "%s", c.elem); else snprintf(type, sizeof type, "<%d x %s>", c.lanes, c.elem);
        if (c.space) snprintf(as, sizeof as, "ptr addrspace(%d)", c.space); else snprintf(as, sizeof as, "ptr");
        const int off = c.store, at = off + 1;
        if ((c.store && !nvmtl_vm_value(&a[0], &n[0], type)) || !nvmtl_vm_value(&a[off], &n[off], "i64") || !nvmtl_vm_value(&a[at], &n[at], "ptr")) continue;
        if (!c.store) { name = l; while (*name == ' ') name++; const char *e = strstr(name, " = "); if (*name != '%' || !e || e > p) continue; name_n = (int)(e - name); }
        nvmtl_ab_put(&o, done, (size_t)(l - done)); done = strchr(rest, '\n'); if (!done) done = rest + strlen(rest);
        const char *mem = c.half ? (c.store && c.mode != 'e' ? "i16" : "half") : c.elem; const int k = id++;
        nvmtl_ab_f(&o, "  %%nvmtl.vm%d.b = mul i64 %.*s, %d\n", k, n[off], a[off], c.stride);
        for (int i = 0; i < c.lanes; i++) {
            nvmtl_ab_f(&o, "  %%nvmtl.vm%d.i%d = add i64 %%nvmtl.vm%d.b, %d\n  %%nvmtl.vm%d.p%d = getelementptr inbounds %s, %s %.*s, i64 %%nvmtl.vm%d.i%d\n", k, i, k, i, k, i, mem, as, n[at], a[at], k, i);
            char v[40]; snprintf(v, sizeof v, "%%nvmtl.vm%d.v%d", k, i);
            if (c.store) {
                if (c.lanes > 1) nvmtl_ab_f(&o, "  %s = extractelement %s %.*s, i32 %d\n", v, type, n[0], a[0], i);
                const int vn = c.lanes > 1 ? (int)strlen(v) : n[0]; const char *vp = c.lanes > 1 ? v : a[0];
                if (c.half && c.mode == 'e') nvmtl_ab_f(&o, "  %%nvmtl.vm%d.h%d = fptrunc float %.*s to half\n", k, i, vn, vp);
                else if (c.half) { nvmtl_ab_f(&o, "  %%nvmtl.vm%d.h%d = call i16 @nvmtl.half_rt%c(float %.*s)\n", k, i, c.mode, vn, vp); round[c.mode == 'z' ? 0 : c.mode == 'p' ? 1 : 2] = 1; }
                if (c.half) nvmtl_ab_f(&o, "  store %s %%nvmtl.vm%d.h%d, %s %%nvmtl.vm%d.p%d, align 2%s", mem, k, i, as, k, i, i + 1 < c.lanes ? "\n" : "");
                else nvmtl_ab_f(&o, "  store %s %.*s, %s %%nvmtl.vm%d.p%d, align %d%s", mem, vn, vp, as, k, i, c.size, i + 1 < c.lanes ? "\n" : "");
                continue;
            }
            char res[40]; snprintf(res, sizeof res, "%%nvmtl.vm%d.%c%d", k, c.half ? 'h' : 'v', i);   // what memory holds
            const int whole = c.lanes == 1;
            if (whole && !c.half) { nvmtl_ab_f(&o, "  %.*s = load %s, %s %%nvmtl.vm%d.p%d, align %d", name_n, name, mem, as, k, i, c.size); continue; }
            nvmtl_ab_f(&o, "  %s = load %s, %s %%nvmtl.vm%d.p%d, align %d\n", res, mem, as, k, i, c.size);
            if (whole) { nvmtl_ab_f(&o, "  %.*s = fpext half %s to float", name_n, name, res); continue; }
            if (c.half) nvmtl_ab_f(&o, "  %s = fpext half %s to float\n", v, res);
            if (i + 1 == c.lanes) nvmtl_ab_f(&o, "  %.*s", name_n, name); else nvmtl_ab_f(&o, "  %%nvmtl.vm%d.r%d", k, i);
            if (!i) nvmtl_ab_f(&o, " = insertelement %s undef, %s %s, i32 0\n", type, c.elem, v);
            else nvmtl_ab_f(&o, " = insertelement %s %%nvmtl.vm%d.r%d, %s %s, i32 %d%s", type, k, i - 1, c.elem, v, i, i + 1 < c.lanes ? "\n" : "");
        }
        p = done - 6;   // the loop adds them back
    }
    if (!id) return NULL;
    nvmtl_ab_put(&o, done, strlen(done));
    for (int k = 0; k < 3; k++) if (round[k]) nvmtl_vm_rounding(&defs, "zpn"[k]);
    if (o.bad || defs.bad) { free(o.p); free(defs.p); return NULL; }
    if (!defs.p) return o.p;
    char *at = strstr(o.p, "\nattributes #"), *meta = strstr(o.p, "\n!"); if (!at || (meta && meta < at)) at = meta;
    const size_t head = at ? (size_t)(at + 1 - o.p) : o.n;
    char *out = malloc(o.n + defs.n + 1);
    if (out) { memcpy(out, o.p, head); memcpy(out + head, defs.p, defs.n); memcpy(out + head + defs.n, o.p + head, o.n - head + 1); }
    free(o.p); free(defs.p); return out;
}
