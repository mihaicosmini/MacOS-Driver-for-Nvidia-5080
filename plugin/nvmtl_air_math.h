#pragma once
// Float functions of the Metal standard library that the translator refuses or gets badly wrong.
//
// Refused: nextafter; sinpi, cospi and tanpi of a vector; ldexp of a half. The whole shader was lost.
// Wrong, measured on an RTX 5080:
//   tanh with fast math (the default)  NaN from about |x| = 89 on: (e^x - e^-x) / (e^x + e^-x) is inf / inf
//   atan2(0, 0)                        2.356 instead of 0, and 2.356 instead of pi for atan2(0, -0)
//   fmod(x, x)                         x instead of 0 for some x (245, 510): x / x comes out just below 1
//   fmod, atan2, sinh and others of -0  0 instead of -0
//   asinh, acosh                       infinite when x * x overflows: from 1.8e19 on, from 256 on for a half
//   acosh below -1                     -inf instead of NaN
//   sinh, cosh                         infinite from 88.7 on, where the result still fits up to 89.4
//   sinh, asinh, atanh, precise tanh   1e-5 gives 1.0088e-5 or 0: near 0 two almost equal numbers are subtracted
//
// As in nvmtl_air_builtins.h, the declaration becomes a function in the module and the calls are renamed to it. The bodies
// below are for a 32-bit scalar. A half goes through the 32-bit function, a vector through the scalar one per component.
// sin, asin and the like are less exact than Metal promises as well, but within what games and UI code accept; they are
// left alone.
#include "nvmtl_air_builtins.h"

// In a body @X is the name of the original function without its type ("air.fast_tanh"), @E its prefix ("air." or
// "air.fast_"). The operands are %a and %b, the result is %r.
#define NVMTL_AM_ABS "  %u = bitcast float %a to i32\n  %m = and i32 %u, 2147483647\n  %s = and i32 %u, -2147483648\n  %x = bitcast i32 %m to float\n"
#define NVMTL_AM_SIGNED "  %vi = bitcast float %v to i32\n  %vm = and i32 %vi, 2147483647\n  %ri = or i32 %vm, %s\n  %r = bitcast i32 %ri to float\n"   // %v with the sign of %a
typedef struct { const char *name; int args, exact, vector_only; const char *body; } nvmtl_am_fn;   // exact: only without fast_
static const nvmtl_am_fn NVMTL_AM[] = {
    { "tanh", 1, 0, 0, NVMTL_AM_ABS
        "  %big = fcmp ogt float %x, 2.000000e+01\n  %c = select i1 %big, float 2.000000e+01, float %x\n  %t = call float @X.f32(float %c)\n"
        "  %z = fmul float %x, %x\n"   // x - x^3/3 + 2x^5/15 - 17x^7/315
        "  %p1 = fmul float %z, 0xBFABA1BA20000000\n  %p2 = fadd float %p1, 0x3FC1111120000000\n  %p3 = fmul float %p2, %z\n  %p4 = fadd float %p3, 0xBFD5555560000000\n"
        "  %p5 = fmul float %p4, %z\n  %p6 = fmul float %p5, %x\n  %p7 = fadd float %p6, %x\n"
        "  %small = fcmp olt float %x, 1.250000e-01\n  %v = select i1 %small, float %p7, float %t\n" NVMTL_AM_SIGNED },
    { "sinh", 1, 0, 0, NVMTL_AM_ABS
        "  %q = fmul float %x, 5.000000e-01\n  %e = call float @Eexp.f32(float %q)\n  %f = fmul float %e, 5.000000e-01\n  %g = fmul float %f, %e\n"
        "  %t = call float @X.f32(float %x)\n  %big = fcmp ogt float %x, 8.800000e+01\n  %w = select i1 %big, float %g, float %t\n"
        "  %z = fmul float %x, %x\n"   // x + x^3/6 + x^5/120 + x^7/5040 + x^9/362880
        "  %p1 = fmul float %z, 0x3EC71DE3A0000000\n  %p2 = fadd float %p1, 0x3F2A01A020000000\n  %p3 = fmul float %p2, %z\n  %p4 = fadd float %p3, 0x3F81111120000000\n"
        "  %p5 = fmul float %p4, %z\n  %p6 = fadd float %p5, 0x3FC5555560000000\n  %p7 = fmul float %p6, %z\n  %p8 = fmul float %p7, %x\n  %p9 = fadd float %p8, %x\n"
        "  %small = fcmp olt float %x, 1.000000e+00\n  %v = select i1 %small, float %p9, float %w\n" NVMTL_AM_SIGNED },
    { "cosh", 1, 0, 0, NVMTL_AM_ABS
        "  %q = fmul float %x, 5.000000e-01\n  %e = call float @Eexp.f32(float %q)\n  %f = fmul float %e, 5.000000e-01\n  %g = fmul float %f, %e\n"
        "  %t = call float @X.f32(float %a)\n  %big = fcmp ogt float %x, 8.800000e+01\n  %r = select i1 %big, float %g, float %t\n" },
    { "asinh", 1, 0, 0, NVMTL_AM_ABS
        "  %lx = call float @Elog.f32(float %x)\n  %g = fadd float %lx, 0x3FE62E4300000000\n"   // log(x) + log(2)
        "  %t = call float @X.f32(float %x)\n  %big = fcmp ogt float %x, 1.000000e+09\n  %w = select i1 %big, float %g, float %t\n"
        "  %z = fmul float %x, %x\n"   // x - x^3/6 + 3x^5/40 - 15x^7/336 + 105x^9/3456
        "  %p1 = fmul float %z, 0x3F9F1C71C0000000\n  %p2 = fadd float %p1, 0xBFA6DB6DC0000000\n  %p3 = fmul float %p2, %z\n  %p4 = fadd float %p3, 0x3FB3333340000000\n"
        "  %p5 = fmul float %p4, %z\n  %p6 = fadd float %p5, 0xBFC5555560000000\n  %p7 = fmul float %p6, %z\n  %p8 = fmul float %p7, %x\n  %p9 = fadd float %p8, %x\n"
        "  %small = fcmp olt float %x, 2.500000e-01\n  %v = select i1 %small, float %p9, float %w\n" NVMTL_AM_SIGNED },
    { "acosh", 1, 0, 0,
        "  %lx = call float @Elog.f32(float %a)\n  %g = fadd float %lx, 0x3FE62E4300000000\n"
        "  %t = call float @X.f32(float %a)\n  %big = fcmp ogt float %a, 1.000000e+09\n  %w = select i1 %big, float %g, float %t\n"
        "  %low = fcmp olt float %a, 1.000000e+00\n  %r = select i1 %low, float 0x7FF8000000000000, float %w\n" },
    { "atanh", 1, 0, 0, NVMTL_AM_ABS
        "  %t = call float @X.f32(float %x)\n  %z = fmul float %x, %x\n"   // x + x^3/3 + x^5/5 + x^7/7 + x^9/9
        "  %p1 = fmul float %z, 0x3FBC71C720000000\n  %p2 = fadd float %p1, 0x3FC24924A0000000\n  %p3 = fmul float %p2, %z\n  %p4 = fadd float %p3, 0x3FC99999A0000000\n"
        "  %p5 = fmul float %p4, %z\n  %p6 = fadd float %p5, 0x3FD5555560000000\n  %p7 = fmul float %p6, %z\n  %p8 = fmul float %p7, %x\n  %p9 = fadd float %p8, %x\n"
        "  %small = fcmp olt float %x, 1.875000e-01\n  %v = select i1 %small, float %p9, float %t\n" NVMTL_AM_SIGNED },
    { "atan2", 2, 0, 0,   // the sign is always that of a; both 0: 0 or pi by the sign of b
        "  %t = call float @X.f32(float %a, float %b)\n  %u = bitcast float %a to i32\n  %w = bitcast float %b to i32\n  %o = or i32 %u, %w\n  %m = and i32 %o, 2147483647\n"
        "  %zero = icmp eq i32 %m, 0\n  %neg = icmp slt i32 %w, 0\n  %p = select i1 %neg, i32 1078530011, i32 0\n  %s = and i32 %u, -2147483648\n"
        "  %f = bitcast i32 %p to float\n  %v = select i1 %zero, float %f, float %t\n" NVMTL_AM_SIGNED },
    { "fmod", 2, 0, 0,    // one step back when a / b was rounded over a whole number: |t| = |b| or more, or t has the other sign
        "  %t = call float @X.f32(float %a, float %b)\n  %u = bitcast float %a to i32\n  %w = bitcast float %b to i32\n  %k = bitcast float %t to i32\n"
        "  %wm = and i32 %w, 2147483647\n  %km = and i32 %k, 2147483647\n  %s = and i32 %u, -2147483648\n  %y = bitcast i32 %wm to float\n  %x = bitcast i32 %km to float\n"
        "  %d = fsub float %x, %y\n  %ge = icmp uge i32 %km, %wm\n  %sx = xor i32 %k, %u\n  %other = icmp slt i32 %sx, 0\n  %some = icmp ne i32 %km, 0\n  %back = and i1 %other, %some\n"
        "  %step = or i1 %ge, %back\n  %nz = icmp ne i32 %wm, 0\n  %fin = icmp ult i32 %km, 2139095040\n  %c0 = and i1 %step, %nz\n  %c = and i1 %c0, %fin\n"
        "  %v = select i1 %c, float %d, float %x\n" NVMTL_AM_SIGNED },
    { "sinpi", 1, 0, 1, NULL }, { "cospi", 1, 0, 1, NULL }, { "tanpi", 1, 0, 1, NULL },
    { "ldexp", 2, 1, 0, NULL }, { "nextafter", 2, 1, 0, NULL },
};
typedef struct { const nvmtl_am_fn *f; int fast, lanes, half; } nvmtl_am_call;

// Reads `[fast_]fam.[vN]f32(`, the text after "@air.". 1 when it is one of ours.
static int nvmtl_am_parse(const char *p, nvmtl_am_call *c) {
    const int fast = !strncmp(p, "fast_", 5); if (fast) p += 5;
    for (size_t k = 0; k < sizeof NVMTL_AM / sizeof *NVMTL_AM; k++) {
        const nvmtl_am_fn *f = &NVMTL_AM[k]; const size_t n = strlen(f->name);
        if (strncmp(p, f->name, n) || p[n] != '.') continue;
        const char *q = p + n + 1; *c = (nvmtl_am_call){ f, fast, 1, 0 };
        if (*q == 'v') { c->lanes = q[1] - '0'; if (c->lanes < 2 || c->lanes > 4) return 0; q += 2; }
        if (!strncmp(q, "f16", 3)) c->half = 1; else if (strncmp(q, "f32", 3)) return 0;
        // ldexp also names its exponent in some versions of the compiler: only the plain form is known
        if (q[3] != '(' || (f->exact && fast)) return 0;
        if (f->vector_only && c->lanes == 1) return 0;
        return strcmp(f->name, "ldexp") || c->half;
    }
    return 0;
}
// Adds `declare <ret> @<name>(<args>)` unless the module or we have it.
static void nvmtl_am_native(nvmtl_ab_out *decls, const char *body, const char *ret, const char *name, const char *args) {
    char call[96]; snprintf(call, sizeof call, " @%s(", name);
    for (const char *p = body; (p = strstr(p, call)); p++) { const char *l = p; while (l > body && l[-1] != '\n') l--; if (!strncmp(l, "declare ", 8)) return; }
    if (decls->p && strstr(decls->p, call)) return;
    nvmtl_ab_f(decls, "declare %s @%s(%s)\n", ret, name, args);
}
static void nvmtl_am_need(nvmtl_ab_out *defs, nvmtl_ab_out *decls, const char *body, nvmtl_am_call c) {
    const char *fam = c.f->name, *fast = c.fast ? "fast_" : "", *T = c.half ? "half" : "float", *sfx = c.half ? "f16" : "f32";
    const int ldexp_ = !strcmp(fam, "ldexp"), two = c.f->args == 2; char type[20], second[20], v[4] = "", def[112];
    if (c.lanes > 1) { snprintf(type, sizeof type, "<%d x %s>", c.lanes, T); snprintf(v, sizeof v, "v%d", c.lanes); } else snprintf(type, sizeof type, "%s", T);
    if (!ldexp_) snprintf(second, sizeof second, "%s", type);
    else if (c.lanes > 1) snprintf(second, sizeof second, "<%d x i32>", c.lanes); else snprintf(second, sizeof second, "i32");
    snprintf(def, sizeof def, "define internal %s @nvmtl.%s%s.%s%s(", type, fast, fam, v, sfx);
    if (defs->p && strstr(defs->p, def)) return;
    const char *t2 = ldexp_ ? "i32" : T; char fn[64];
    if (c.lanes > 1) {
        const int own = !c.f->vector_only; nvmtl_am_call one = c; one.lanes = 1;
        snprintf(fn, sizeof fn, "%s.%s%s.%s", own ? "nvmtl" : "air", fast, fam, sfx);
        if (own) nvmtl_am_need(defs, decls, body, one); else nvmtl_am_native(decls, body, T, fn, T);
        nvmtl_ab_f(defs, "%s%s %%a", def, type); if (two) nvmtl_ab_f(defs, ", %s %%b", second); nvmtl_ab_f(defs, ") {\n");
        for (int l = 0; l < c.lanes; l++) {
            nvmtl_ab_f(defs, "  %%a%d = extractelement %s %%a, i32 %d\n", l, type, l);
            if (two) nvmtl_ab_f(defs, "  %%b%d = extractelement %s %%b, i32 %d\n", l, second, l);
            nvmtl_ab_f(defs, "  %%x%d = call %s @%s(%s %%a%d", l, T, fn, T, l); if (two) nvmtl_ab_f(defs, ", %s %%b%d", t2, l);
            nvmtl_ab_f(defs, ")\n");
            char to[8] = "r", from[8] = "undef"; if (l + 1 < c.lanes) snprintf(to, sizeof to, "v%d", l); if (l) snprintf(from, sizeof from, "%%v%d", l - 1);
            nvmtl_ab_f(defs, "  %%%s = insertelement %s %s, %s %%x%d, i32 %d\n", to, type, from, T, l, l);
        }
        nvmtl_ab_f(defs, "  ret %s %%r\n}\n", type); return;
    }
    if (!strcmp(fam, "nextafter")) {   // one step of the bit pattern, away from or towards 0
        const int B = c.half ? 16 : 32; const long M = c.half ? 0x7fff : 0x7fffffff, S = -M - 1, inf = c.half ? 0x7c00 : 0x7f800000, nan = c.half ? 0x7e00 : 0x7fc00000;
        nvmtl_ab_f(defs, "%s%s %%a, %s %%b) {\n  %%u = bitcast %s %%a to i%d\n  %%w = bitcast %s %%b to i%d\n", def, T, T, T, B, T, B);
        nvmtl_ab_f(defs, "  %%um = and i%d %%u, %ld\n  %%wm = and i%d %%w, %ld\n  %%ws = and i%d %%w, %ld\n", B, M, B, M, B, S);
        nvmtl_ab_f(defs, "  %%un = sub i%d 0, %%um\n  %%wn = sub i%d 0, %%wm\n  %%ug = icmp slt i%d %%u, 0\n  %%wg = icmp slt i%d %%w, 0\n", B, B, B, B);
        nvmtl_ab_f(defs, "  %%uk = select i1 %%ug, i%d %%un, i%d %%um\n  %%wk = select i1 %%wg, i%d %%wn, i%d %%wm\n", B, B, B, B);   // ordered like the values
        nvmtl_ab_f(defs, "  %%up = icmp sgt i%d %%wk, %%uk\n  %%away = xor i1 %%up, %%ug\n  %%st = select i1 %%away, i%d 1, i%d -1\n  %%n0 = add i%d %%u, %%st\n", B, B, B, B);
        nvmtl_ab_f(defs, "  %%z = icmp eq i%d %%um, 0\n  %%tiny = or i%d %%ws, 1\n  %%n1 = select i1 %%z, i%d %%tiny, i%d %%n0\n", B, B, B, B);
        nvmtl_ab_f(defs, "  %%eq = icmp eq i%d %%uk, %%wk\n  %%n2 = select i1 %%eq, i%d %%w, i%d %%n1\n", B, B, B);
        nvmtl_ab_f(defs, "  %%na = icmp ugt i%d %%um, %ld\n  %%nb = icmp ugt i%d %%wm, %ld\n  %%nn = or i1 %%na, %%nb\n  %%n3 = select i1 %%nn, i%d %ld, i%d %%n2\n", B, inf, B, inf, B, nan, B);
        nvmtl_ab_f(defs, "  %%r = bitcast i%d %%n3 to %s\n  ret %s %%r\n}\n", B, T, T); return;
    }
    if (c.half) {
        snprintf(fn, sizeof fn, "%s.%s%s.f32", ldexp_ ? "air" : "nvmtl", fast, fam);
        nvmtl_am_call wide = c; wide.half = 0;
        if (ldexp_) nvmtl_am_native(decls, body, "float", fn, "float, i32"); else nvmtl_am_need(defs, decls, body, wide);
        nvmtl_ab_f(defs, "%shalf %%a", def); if (two) nvmtl_ab_f(defs, ", %s %%b", t2);
        nvmtl_ab_f(defs, ") {\n  %%x = fpext half %%a to float\n"); if (two && !ldexp_) nvmtl_ab_f(defs, "  %%y = fpext half %%b to float\n");
        nvmtl_ab_f(defs, "  %%w = call float @%s(float %%x", fn); if (two) nvmtl_ab_f(defs, ldexp_ ? ", i32 %%b" : ", float %%y");
        nvmtl_ab_f(defs, ")\n  %%r = fptrunc float %%w to half\n  ret half %%r\n}\n"); return;
    }
    nvmtl_ab_f(defs, "%sfloat %%a", def); if (two) nvmtl_ab_f(defs, ", float %%b"); nvmtl_ab_f(defs, ") {\n");
    for (const char *p = c.f->body, *n; ; p = n + 2) {
        n = strchr(p, '@'); if (!n) { nvmtl_ab_put(defs, p, strlen(p)); break; }
        nvmtl_ab_put(defs, p, (size_t)(n - p)); char name[64];
        if (n[1] == 'X') snprintf(name, sizeof name, "air.%s%s.f32", fast, fam);
        else snprintf(name, sizeof name, "air.%s%.*s", fast, (int)strcspn(n + 2, "("), n + 2);
        if (n[1] == 'X') nvmtl_ab_f(defs, "@air.%s%s", fast, fam); else nvmtl_ab_f(defs, "@air.%s", fast);
        nvmtl_am_native(decls, body, "float", name, n[1] == 'X' && two ? "float, float" : "float");
    }
    nvmtl_ab_f(defs, "  ret float %%r\n}\n");
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_air_math(const char *ll) {
    nvmtl_ab_out defs = { 0 }, decls = { 0 }, o = { 0 }; nvmtl_am_call c; int found = 0;
    if (!ll) return NULL;
    for (const char *p = ll; !found && (p = strstr(p, "\ndeclare ")); p++) {
        const char *e = strchr(p + 1, '\n'), *n = strstr(p, " @air.");
        found = n && (!e || n < e) && nvmtl_am_parse(n + 6, &c);
    }
    if (!found || strstr(ll, "\n; nvmtl math\n")) return NULL;   // ours already
    const char *done = ll;
    for (const char *p = ll; (p = strstr(p, "@air.")); p += 5) {
        if (!nvmtl_am_parse(p + 5, &c)) continue;
        const char *l = p; while (l > ll && l[-1] != '\n') l--;
        if (!strncmp(l, "declare ", 8)) { const char *e = strchr(p, '\n'); nvmtl_ab_put(&o, done, (size_t)(l - done)); done = e ? e + 1 : p + strlen(p); }
        else { nvmtl_ab_put(&o, done, (size_t)(p - done)); nvmtl_ab_f(&o, "@nvmtl."); done = p + 5; }
    }
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    nvmtl_ab_f(&defs, "\n; nvmtl math\n");
    for (const char *p = ll; (p = strstr(p, "\ndeclare ")); p++) {
        const char *e = strchr(p + 1, '\n'), *n = strstr(p, " @air.");
        if (n && (!e || n < e) && nvmtl_am_parse(n + 6, &c)) nvmtl_am_need(&defs, &decls, o.p, c);
    }
    if (decls.p) nvmtl_ab_put(&defs, decls.p, decls.n);
    char *at = strstr(o.p, "\nattributes #"), *meta = strstr(o.p, "\n!"); if (!at || (meta && meta < at)) at = meta;
    const size_t head = at ? (size_t)(at + 1 - o.p) : o.n;
    char *out = defs.bad || decls.bad ? NULL : malloc(o.n + defs.n + 2);
    if (out) { memcpy(out, o.p, head); memcpy(out + head, defs.p, defs.n); memcpy(out + head + defs.n, o.p + head, o.n - head + 1); }
    free(o.p); free(defs.p); free(decls.p); return out;
}
