#pragma once
// Integer functions of the Metal standard library that the translator has no lowering for.
//
// A shader that calls one is refused as a whole. The translator knows rotate, mul_hi, mad_hi and mad_sat for a scalar
// 32-bit integer only, clz and ctz for scalars, reverse_bits up to 32 bits, extract_bits and insert_bits for all but
// 64-bit vectors, and median3 not at all. Each missing one is a line such as
//     declare i16 @air.rotate.i16(i16, i16) local_unnamed_addr
// It is replaced by a function with the same signature, written in plain integer IR, and the calls are renamed to it:
//     define internal i16 @nvmtl.rotate.i16(i16 %a, i16 %b) { ... }
// A vector function calls the scalar one per component. Modules that declare none of these are left alone.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *p; size_t n, cap; int bad; } nvmtl_ab_out;
static void nvmtl_ab_put(nvmtl_ab_out *o, const char *p, size_t n) {
    if (o->bad) return;
    if (o->n + n + 1 > o->cap) {
        const size_t cap = (o->n + n + 1) * 2; char *b = realloc(o->p, cap);
        if (!b) { o->bad = 1; return; }
        o->p = b; o->cap = cap;
    }
    memcpy(o->p + o->n, p, n); o->n += n; o->p[o->n] = 0;
}
__attribute__((format(printf, 2, 3))) static void nvmtl_ab_f(nvmtl_ab_out *o, const char *f, ...) {
    char t[512]; va_list v; va_start(v, f); const int n = vsnprintf(t, sizeof t, f, v); va_end(v);
    if (n < 0 || (size_t)n >= sizeof t) { o->bad = 1; return; }
    nvmtl_ab_put(o, t, (size_t)n);
}

// kind: 1 scalar i32 is native, 2 every scalar is native, 3 scalars up to 32 bits and vectors of 32 bits are native,
// 4 only 64-bit vectors are missing, 0 nothing is native
typedef struct { const char *name; int sign, args, scalars, kind; } nvmtl_ab_fn;   // `scalars`: trailing i32 or i1 operands
static const nvmtl_ab_fn NVMTL_AB[] = {
    { "rotate", 0, 2, 0, 1 }, { "mul_hi", 1, 2, 0, 1 }, { "mad_hi", 1, 3, 0, 1 }, { "mad_sat", 1, 3, 0, 1 },
    { "median3", 1, 3, 0, 0 }, { "clz", 0, 1, 1, 2 }, { "ctz", 0, 1, 1, 2 }, { "reverse_bits", 0, 1, 0, 3 },
    { "extract_bits", 1, 1, 2, 4 }, { "insert_bits", 1, 2, 2, 4 },
};
typedef struct { const nvmtl_ab_fn *f; char sign; int lanes, bits; } nvmtl_ab_call;   // sign 's', 'u' or 0

// Reads `fam[.s|.u].[vN]iB(`, the text after "@air.". 1 when it is one of ours and the translator refuses it.
static int nvmtl_ab_parse(const char *p, nvmtl_ab_call *c) {
    for (size_t k = 0; k < sizeof NVMTL_AB / sizeof *NVMTL_AB; k++) {
        const nvmtl_ab_fn *f = &NVMTL_AB[k]; const size_t n = strlen(f->name);
        if (strncmp(p, f->name, n) || p[n] != '.') continue;
        const char *q = p + n + 1; *c = (nvmtl_ab_call){ f, 0, 1, 0 };
        if (f->sign) { if ((*q != 's' && *q != 'u') || q[1] != '.') return 0; c->sign = *q; q += 2; }
        if (*q == 'v') { c->lanes = q[1] - '0'; if (c->lanes < 2 || c->lanes > 4) return 0; q += 2; }
        if (*q++ != 'i') return 0;
        while (*q >= '0' && *q <= '9' && c->bits < 100) c->bits = c->bits * 10 + (*q++ - '0');
        if (*q != '(' || (c->bits != 8 && c->bits != 16 && c->bits != 32 && c->bits != 64)) return 0;
        switch (f->kind) {
            case 1: return c->lanes > 1 || c->bits != 32;
            case 2: return c->lanes > 1;
            case 3: return c->bits == 64 || (c->lanes > 1 && c->bits != 32);
            case 4: return c->lanes > 1 && c->bits == 64;
            default: return 1;
        }
    }
    return 0;
}
static void nvmtl_ab_name(char *t, size_t cap, nvmtl_ab_call c) {   // what the scalar or vector function is called
    char s[4] = ""; if (c.sign) snprintf(s, sizeof s, ".%c", c.sign);
    char v[4] = ""; if (c.lanes > 1) snprintf(v, sizeof v, "v%d", c.lanes);
    char probe[48]; nvmtl_ab_call unused;
    snprintf(probe, sizeof probe, "%s%s.%si%d(", c.f->name, s, v, c.bits);
    snprintf(t, cap, "@%s.%.*s", nvmtl_ab_parse(probe, &unused) ? "nvmtl" : "air", (int)strlen(probe) - 1, probe);
}
// Adds the function to `o` with everything it calls, unless `ll` or `o` has it already.
static void nvmtl_ab_need(nvmtl_ab_out *o, const char *ll, nvmtl_ab_call c);
static void nvmtl_ab_other(nvmtl_ab_out *o, const char *ll, const char *fam, char sign, int bits, char *name, size_t cap) {
    for (size_t k = 0; k < sizeof NVMTL_AB / sizeof *NVMTL_AB; k++) if (!strcmp(NVMTL_AB[k].name, fam)) {
        const nvmtl_ab_call c = { &NVMTL_AB[k], NVMTL_AB[k].sign ? sign : 0, 1, bits };
        nvmtl_ab_need(o, ll, c); nvmtl_ab_name(name, cap, c);
    }
}
static void nvmtl_ab_scalar(nvmtl_ab_out *o, nvmtl_ab_call c, const char *other) {
    const int B = c.bits, s = c.sign == 's'; const char *f = c.f->name;
    if (!strcmp(f, "rotate")) {
        nvmtl_ab_f(o, "  %%n = and i%d %%b, %d\n  %%m = sub i%d 0, %%b\n  %%k = and i%d %%m, %d\n", B, B - 1, B, B, B - 1);
        nvmtl_ab_f(o, "  %%h = shl i%d %%a, %%n\n  %%l = lshr i%d %%a, %%k\n  %%r = or i%d %%h, %%l\n", B, B, B);
    } else if (!strcmp(f, "median3")) {   // max(min(a, b), min(max(a, b), c))
        const char *lt = s ? "slt" : "ult";
        nvmtl_ab_f(o, "  %%ab = icmp %s i%d %%a, %%b\n  %%lo = select i1 %%ab, i%d %%a, i%d %%b\n  %%hi = select i1 %%ab, i%d %%b, i%d %%a\n", lt, B, B, B, B, B);
        nvmtl_ab_f(o, "  %%hc = icmp %s i%d %%hi, %%c\n  %%m = select i1 %%hc, i%d %%hi, i%d %%c\n", lt, B, B, B);
        nvmtl_ab_f(o, "  %%ml = icmp %s i%d %%m, %%lo\n  %%r = select i1 %%ml, i%d %%lo, i%d %%m\n", lt, B, B, B);
    } else if (!strcmp(f, "reverse_bits")) {   // 64 bits: each half reversed, and the halves exchanged
        nvmtl_ab_f(o, "  %%l = trunc i64 %%a to i32\n  %%s = lshr i64 %%a, 32\n  %%h = trunc i64 %%s to i32\n");
        nvmtl_ab_f(o, "  %%rl = call i32 %s(i32 %%l)\n  %%rh = call i32 %s(i32 %%h)\n", other, other);
        nvmtl_ab_f(o, "  %%x = zext i32 %%rl to i64\n  %%y = zext i32 %%rh to i64\n  %%z = shl i64 %%x, 32\n  %%r = or i64 %%z, %%y\n");
    } else if (!strcmp(f, "mad_hi")) {
        nvmtl_ab_f(o, "  %%h = call i%d %s(i%d %%a, i%d %%b)\n  %%r = add i%d %%h, %%c\n", B, other, B, B, B);
    } else if (B < 32) {   // mul_hi and mad_sat of 8 and 16 bits fit in 32
        const char *x = s ? "sext" : "zext";
        nvmtl_ab_f(o, "  %%x = %s i%d %%a to i32\n  %%y = %s i%d %%b to i32\n  %%p = mul i32 %%x, %%y\n", x, B, x, B);
        if (!strcmp(f, "mul_hi")) { nvmtl_ab_f(o, "  %%q = lshr i32 %%p, %d\n  %%r = trunc i32 %%q to i%d\n", B, B); }
        else {
            const long max = s ? (1L << (B - 1)) - 1 : (1L << B) - 1, min = s ? -(1L << (B - 1)) : 0;
            nvmtl_ab_f(o, "  %%z = %s i%d %%c to i32\n  %%t = add i32 %%p, %%z\n  %%g = icmp %s i32 %%t, %ld\n  %%u = select i1 %%g, i32 %ld, i32 %%t\n", x, B, s ? "sgt" : "ugt", max, max);
            if (s) nvmtl_ab_f(o, "  %%w = icmp slt i32 %%u, %ld\n  %%v = select i1 %%w, i32 %ld, i32 %%u\n", min, min);
            nvmtl_ab_f(o, "  %%r = trunc i32 %%%s to i%d\n", s ? "v" : "u", B);
        }
    } else if (!strcmp(f, "mul_hi")) {   // 64 bits, from four products of 32-bit halves
        nvmtl_ab_f(o, "  %%a0 = and i64 %%a, 4294967295\n  %%a1 = lshr i64 %%a, 32\n  %%b0 = and i64 %%b, 4294967295\n  %%b1 = lshr i64 %%b, 32\n");
        nvmtl_ab_f(o, "  %%p = mul i64 %%a0, %%b0\n  %%q = mul i64 %%a0, %%b1\n  %%s = mul i64 %%a1, %%b0\n  %%t = mul i64 %%a1, %%b1\n");
        nvmtl_ab_f(o, "  %%c0 = lshr i64 %%p, 32\n  %%q0 = and i64 %%q, 4294967295\n  %%s0 = and i64 %%s, 4294967295\n  %%m0 = add i64 %%c0, %%q0\n  %%m1 = add i64 %%m0, %%s0\n");
        nvmtl_ab_f(o, "  %%q1 = lshr i64 %%q, 32\n  %%s1 = lshr i64 %%s, 32\n  %%m2 = lshr i64 %%m1, 32\n  %%h0 = add i64 %%t, %%q1\n  %%h1 = add i64 %%h0, %%s1\n  %%%s = add i64 %%h1, %%m2\n", s ? "h2" : "r");
        if (s) nvmtl_ab_f(o, "  %%na = ashr i64 %%a, 63\n  %%nb = ashr i64 %%b, 63\n  %%ca = and i64 %%na, %%b\n  %%cb = and i64 %%nb, %%a\n  %%h3 = sub i64 %%h2, %%ca\n  %%r = sub i64 %%h3, %%cb\n");
    } else {   // mad_sat of 64 bits: the 128-bit a * b + c fits when its upper half only repeats the sign
        nvmtl_ab_f(o, "  %%h = call i64 %s(i64 %%a, i64 %%b)\n  %%l = mul i64 %%a, %%b\n  %%t = add i64 %%l, %%c\n  %%o = icmp ult i64 %%t, %%l\n", other);
        if (s) nvmtl_ab_f(o, "  %%k = zext i1 %%o to i64\n  %%cs = ashr i64 %%c, 63\n  %%h0 = add i64 %%h, %%cs\n  %%h1 = add i64 %%h0, %%k\n  %%ts = ashr i64 %%t, 63\n  %%f = icmp eq i64 %%h1, %%ts\n"
                             "  %%n = icmp slt i64 %%h1, 0\n  %%e = select i1 %%n, i64 -9223372036854775808, i64 9223372036854775807\n  %%r = select i1 %%f, i64 %%t, i64 %%e\n");
        else nvmtl_ab_f(o, "  %%n = icmp ne i64 %%h, 0\n  %%e = or i1 %%n, %%o\n  %%r = select i1 %%e, i64 -1, i64 %%t\n");
    }
}
static void nvmtl_ab_need(nvmtl_ab_out *o, const char *ll, nvmtl_ab_call c) {
    char name[64], call[64], type[16], lane[64] = "", other[64] = ""; const char *tail = c.f->scalars == 2 ? "i32" : "i1";
    nvmtl_ab_name(name, sizeof name, c); snprintf(call, sizeof call, "%s(", name);
    if (c.lanes > 1) snprintf(type, sizeof type, "<%d x i%d>", c.lanes, c.bits); else snprintf(type, sizeof type, "i%d", c.bits);
    const int native = !strncmp(name, "@air.", 5);
    if (native) {   // declared already, by the module or by us?
        for (const char *p = ll; (p = strstr(p, call)); p++) { const char *l = p; while (l > ll && l[-1] != '\n') l--; if (!strncmp(l, "declare ", 8)) return; }
        if (o->p && strstr(o->p, call)) return;
        nvmtl_ab_f(o, "declare %s %s(%s", type, name, type);
        for (int k = 1; k < c.f->args; k++) nvmtl_ab_f(o, ", %s", type);
        for (int k = 0; k < c.f->scalars; k++) nvmtl_ab_f(o, ", %s", tail);
        nvmtl_ab_f(o, ")\n"); return;
    }
    char def[96]; snprintf(def, sizeof def, "define internal %s %s", type, call);
    if (o->p && strstr(o->p, def)) return;
    if (c.lanes > 1) nvmtl_ab_other(o, ll, c.f->name, c.sign, c.bits, lane, sizeof lane);
    else if (!strcmp(c.f->name, "mad_hi") || (!strcmp(c.f->name, "mad_sat") && c.bits == 64)) nvmtl_ab_other(o, ll, "mul_hi", c.sign, c.bits, other, sizeof other);
    else if (!strcmp(c.f->name, "reverse_bits")) nvmtl_ab_other(o, ll, "reverse_bits", 0, 32, other, sizeof other);
    nvmtl_ab_f(o, "%s", def);
    for (int k = 0; k < c.f->args; k++) nvmtl_ab_f(o, "%s%s %%%c", k ? ", " : "", type, 'a' + k);
    for (int k = 0; k < c.f->scalars; k++) nvmtl_ab_f(o, ", %s %%i%d", tail, k);
    nvmtl_ab_f(o, ") {\n");
    if (c.lanes == 1) nvmtl_ab_scalar(o, c, other);
    else for (int l = 0; l < c.lanes; l++) {
        for (int k = 0; k < c.f->args; k++) nvmtl_ab_f(o, "  %%%c%d = extractelement %s %%%c, i32 %d\n", 'a' + k, l, type, 'a' + k, l);
        nvmtl_ab_f(o, "  %%x%d = call i%d %s(", l, c.bits, lane);
        for (int k = 0; k < c.f->args; k++) nvmtl_ab_f(o, "%si%d %%%c%d", k ? ", " : "", c.bits, 'a' + k, l);
        for (int k = 0; k < c.f->scalars; k++) nvmtl_ab_f(o, ", %s %%i%d", tail, k);
        nvmtl_ab_f(o, ")\n");
        char to[8] = "r"; if (l + 1 < c.lanes) snprintf(to, sizeof to, "v%d", l);
        if (l) nvmtl_ab_f(o, "  %%%s = insertelement %s %%v%d, i%d %%x%d, i32 %d\n", to, type, l - 1, c.bits, l, l);
        else nvmtl_ab_f(o, "  %%%s = insertelement %s undef, i%d %%x%d, i32 %d\n", to, type, c.bits, l, l);
    }
    nvmtl_ab_f(o, "  ret %s %%r\n}\n", type);
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_air_builtins(const char *ll) {
    nvmtl_ab_out defs = { 0 }, o = { 0 }; nvmtl_ab_call c;
    if (!ll) return NULL;
    for (const char *p = ll; (p = strstr(p, "\ndeclare ")); p++) {
        const char *e = strchr(p + 1, '\n'), *n = strstr(p, " @air.");
        if (n && (!e || n < e) && nvmtl_ab_parse(n + 6, &c)) nvmtl_ab_need(&defs, ll, c);
    }
    if (!defs.p) return NULL;
    const char *done = ll;
    for (const char *p = ll; (p = strstr(p, "@air.")); p += 5) {
        if (!nvmtl_ab_parse(p + 5, &c)) continue;
        const char *l = p; while (l > ll && l[-1] != '\n') l--;
        if (!strncmp(l, "declare ", 8)) {   // the declaration goes: the function takes its place
            const char *e = strchr(p, '\n');
            nvmtl_ab_put(&o, done, (size_t)(l - done)); done = e ? e + 1 : p + strlen(p);
        } else { nvmtl_ab_put(&o, done, (size_t)(p - done)); nvmtl_ab_f(&o, "@nvmtl."); done = p + 5; }
    }
    // Functions go before the attribute groups and metadata, where the module's own end.
    nvmtl_ab_f(&o, "%s", ""); const char *rest = done;
    nvmtl_ab_put(&o, rest, strlen(rest));
    if (o.bad || defs.bad) { free(o.p); free(defs.p); return NULL; }
    char *at = strstr(o.p, "\nattributes #"), *meta = strstr(o.p, "\n!"); if (!at || (meta && meta < at)) at = meta;
    const size_t head = at ? (size_t)(at + 1 - o.p) : o.n;
    char *out = malloc(o.n + defs.n + 2);
    if (out) { memcpy(out, o.p, head); memcpy(out + head, defs.p, defs.n); memcpy(out + head + defs.n, o.p + head, o.n - head + 1); }
    free(o.p); free(defs.p); return out;
}
