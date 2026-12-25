#pragma once
// SIMD-group, quad-group and atomic functions of the Metal standard library that the translator refuses, written with those
// it knows. The declaration becomes a function in the module and the calls are renamed to it, as in nvmtl_air_builtins.h.
//
// simd_product, simd_prefix_inclusive_product, simd_prefix_exclusive_product
//     In log2 steps over the active threads only. The mask of active threads comes from a ballot and the rank of a thread
//     from a prefix sum of ones; the lane of rank k is the k-th set bit of the mask. So the result is right in the last,
//     partly filled SIMD-group of a dispatch and under an `if` that only some of the threads take.
// simd_shuffle_rotate_up, quad_shuffle_rotate_up     by d is a rotation down by the group size - d
// quad_sum, quad_product, quad_min, quad_max, quad_prefix_*     over the active ones of the four lanes, by the same mask. The translator
//     has quad_sum, and quad_min and quad_max for integers, but counts threads that are not active; those are replaced too.
//     Only in a kernel: in a fragment function the helper threads take part, and a ballot does not name them
// quad_broadcast_first     of thread 0, which every quad-group has
// atomic load, store, exchange and compare-exchange of a float     of its bits, which is how Metal compares them
#include "nvmtl_air_builtins.h"

enum { NVMTL_AG_PROD, NVMTL_AG_INCL, NVMTL_AG_EXCL, NVMTL_AG_SROT, NVMTL_AG_QROT, NVMTL_AG_QMIN, NVMTL_AG_QMAX, NVMTL_AG_QPROD, NVMTL_AG_QISUM, NVMTL_AG_QESUM, NVMTL_AG_QIPROD, NVMTL_AG_QEPROD, NVMTL_AG_QSUM, NVMTL_AG_QFIRST, NVMTL_AG_XCHG, NVMTL_AG_LOAD, NVMTL_AG_STORE, NVMTL_AG_CAS };
static const char *const NVMTL_AG[] = { "simd_product.", "simd_prefix_inclusive_product.", "simd_prefix_exclusive_product.", "simd_shuffle_rotate_up.",
    "quad_shuffle_rotate_up.", "quad_min.", "quad_max.", "quad_product.", "quad_prefix_inclusive_sum.", "quad_prefix_exclusive_sum.",
    "quad_prefix_inclusive_product.", "quad_prefix_exclusive_product.", "quad_sum.", "quad_broadcast_first.", "atomic.global.xchg.", "atomic.global.load.", "atomic.global.store.",
    "atomic.global.cmpxchg.weak." };
typedef struct { int op, lanes, bits, flt; char sign, sfx[16]; } nvmtl_ag_call;   // sfx: the type as the name has it, "s.v3i16"

static int nvmtl_ag_parse(const char *p, nvmtl_ag_call *c, int kernel) {
    for (int k = 0; k < (int)(sizeof NVMTL_AG / sizeof *NVMTL_AG); k++) {
        const size_t n = strlen(NVMTL_AG[k]); if (strncmp(p, NVMTL_AG[k], n)) continue;
        const char *q = p += n; *c = (nvmtl_ag_call){ k, 1, 0, 0, 0, "" };
        if ((*q == 's' || *q == 'u') && q[1] == '.') { c->sign = *q; q += 2; }
        if (*q == 'v') { c->lanes = q[1] - '0'; if (c->lanes < 2 || c->lanes > 4) return 0; q += 2; }
        if (*q != 'i' && *q != 'f') return 0;
        c->flt = *q++ == 'f';
        while (*q >= '0' && *q <= '9' && c->bits < 100) c->bits = c->bits * 10 + (*q++ - '0');
        if (*q != '(' || (c->bits != 8 && c->bits != 16 && c->bits != 32) || (c->flt && c->bits == 8) || (size_t)(q - p) >= sizeof c->sfx) return 0;
        memcpy(c->sfx, p, (size_t)(q - p));
        if (k >= NVMTL_AG_QMIN && k <= NVMTL_AG_QSUM && !kernel) return 0;
        if (k >= NVMTL_AG_XCHG) return c->flt && c->bits == 32 && c->lanes == 1;
        return 1;
    }
    return 0;
}
static void nvmtl_ag_native(nvmtl_ab_out *decls, const char *body, const char *ret, const char *name, const char *args) {
    char call[96]; snprintf(call, sizeof call, " @%s(", name);
    for (const char *p = body; (p = strstr(p, call)); p++) { const char *l = p; while (l > body && l[-1] != '\n') l--; if (!strncmp(l, "declare ", 8)) return; }
    if (decls->p && strstr(decls->p, call)) return;
    nvmtl_ab_f(decls, "declare %s @%s(%s)\n", ret, name, args);
}
static void nvmtl_ag_need(nvmtl_ab_out *o, nvmtl_ab_out *decls, const char *body, nvmtl_ag_call c) {
    char type[20], fn[64], args[64]; const char *T = c.flt ? c.bits == 16 ? "half" : "float" : c.bits == 8 ? "i8" : c.bits == 16 ? "i16" : "i32";
    if (c.lanes > 1) snprintf(type, sizeof type, "<%d x %s>", c.lanes, T); else snprintf(type, sizeof type, "%s", T);
    const char *op = c.op == NVMTL_AG_PROD ? "simd_product." : NVMTL_AG[c.op];
    if (c.op <= NVMTL_AG_EXCL || (c.op >= NVMTL_AG_QMIN && c.op <= NVMTL_AG_QSUM)) {
        const int sum = c.op == NVMTL_AG_QSUM || c.op == NVMTL_AG_QISUM || c.op == NVMTL_AG_QESUM;
        const char *mul = c.flt ? sum ? "fadd" : "fmul" : sum ? "add" : "mul"; char one[96] = "";
        for (int l = 0; l < c.lanes; l++) snprintf(one + strlen(one), sizeof one - strlen(one), "%s%s %s", l ? ", " : c.lanes > 1 ? "<" : "", c.lanes > 1 ? T : "", sum ? c.flt ? "0.0" : "0" : c.flt ? "1.0" : "1");
        if (c.lanes > 1) strlcat(one, ">", sizeof one);
        snprintf(fn, sizeof fn, "air.simd_shuffle.%s", c.sfx); snprintf(args, sizeof args, "%s, i16", type); nvmtl_ag_native(decls, body, type, fn, args);
        nvmtl_ag_native(decls, body, "i64", "air.simd_ballot.i64", "i1"); nvmtl_ag_native(decls, body, "i32", "air.simd_prefix_exclusive_sum.u.i32", "i32");
        nvmtl_ag_native(decls, body, "i32", "air.popcount.i32", "i32");
        if (!o->p || !strstr(o->p, "@nvmtl.nth_bit(")) {   // the position of set bit number %k of %m, by halves
            nvmtl_ab_f(o, "define internal i16 @nvmtl.nth_bit(i32 %%m, i32 %%k) {\n");
            for (int s = 0, w = 16; w; s++, w /= 2) {
                char m[8] = "%m", k[8] = "%k", p[8] = "0"; if (s) { snprintf(m, sizeof m, "%%m%d", s); snprintf(k, sizeof k, "%%k%d", s); snprintf(p, sizeof p, "%%p%d", s); }
                nvmtl_ab_f(o, "  %%l%d = and i32 %s, %d\n  %%n%d = call i32 @air.popcount.i32(i32 %%l%d)\n  %%h%d = icmp uge i32 %s, %%n%d\n  %%s%d = lshr i32 %s, %d\n", s, m, (1 << w) - 1, s, s, s, k, s, s, m, w);
                nvmtl_ab_f(o, "  %%m%d = select i1 %%h%d, i32 %%s%d, i32 %%l%d\n  %%d%d = select i1 %%h%d, i32 %%n%d, i32 0\n  %%k%d = sub i32 %s, %%d%d\n", s + 1, s, s, s, s, s, s, s + 1, k, s);
                nvmtl_ab_f(o, "  %%e%d = select i1 %%h%d, i32 %d, i32 0\n  %%p%d = add i32 %s, %%e%d\n", s, s, w, s + 1, p, s);
            }
            nvmtl_ab_f(o, "  %%r = trunc i32 %%p5 to i16\n  ret i16 %%r\n}\n");
        }
        if (c.op >= NVMTL_AG_QMIN) {
            const int order = c.op == NVMTL_AG_QMIN || c.op == NVMTL_AG_QMAX, incl = c.op == NVMTL_AG_QISUM || c.op == NVMTL_AG_QIPROD, excl = c.op == NVMTL_AG_QESUM || c.op == NVMTL_AG_QEPROD;
            const char *cmp = c.flt ? c.op == NVMTL_AG_QMIN ? "fcmp olt" : "fcmp ogt" : c.sign == 'u' ? c.op == NVMTL_AG_QMIN ? "icmp ult" : "icmp ugt" : c.op == NVMTL_AG_QMIN ? "icmp slt" : "icmp sgt";
            char pick[16]; if (c.lanes > 1) snprintf(pick, sizeof pick, "<%d x i1>", c.lanes); else snprintf(pick, sizeof pick, "i1");
            nvmtl_ab_f(o, "define internal %s @nvmtl.%s%s(%s %%x) {\n", type, op, c.sfx, type);
            nvmtl_ab_f(o, "  %%b = call i64 @air.simd_ballot.i64(i1 true)\n  %%m = trunc i64 %%b to i32\n  %%k = call i32 @air.simd_prefix_exclusive_sum.u.i32(i32 1)\n"
                          "  %%w = call i16 @nvmtl.nth_bit(i32 %%m, i32 %%k)\n  %%l = zext i16 %%w to i32\n  %%q = and i32 %%l, 28\n  %%c = and i32 %%l, 3\n");
            for (int j = 0; j < 4; j++) {
                char acc[8] = "%x", to[8] = "r"; if (j) snprintf(acc, sizeof acc, "%%v%d", j - 1); else if (!order) strlcpy(acc, one, sizeof acc); if (j < 3) snprintf(to, sizeof to, "v%d", j);
                nvmtl_ab_f(o, "  %%l%d = or i32 %%q, %d\n  %%t%d = trunc i32 %%l%d to i16\n  %%s%d = lshr i32 %%m, %%l%d\n  %%o%d = and i32 %%s%d, 1\n  %%a%d = icmp ne i32 %%o%d, 0\n", j, j, j, j, j, j, j, j, j, j);
                if (incl || excl) nvmtl_ab_f(o, "  %%e%d = icmp %s i32 %d, %%c\n  %%g%d = and i1 %%a%d, %%e%d\n", j, incl ? "ule" : "ult", j, j, j, j);
                nvmtl_ab_f(o, "  %%y%d = call %s @%s(%s %%x, i16 %%t%d)\n  %%z%d = select i1 %%%c%d, %s %%y%d, %s %s\n", j, type, fn, type, j, j, incl || excl ? 'g' : 'a', j, type, j, type, order ? "%x" : one);
                if (order) nvmtl_ab_f(o, "  %%p%d = %s %s %%z%d, %s\n  %%%s = select %s %%p%d, %s %%z%d, %s %s\n", j, cmp, type, j, acc, to, pick, j, type, j, type, acc);
                else nvmtl_ab_f(o, "  %%%s = %s %s %s, %%z%d\n", to, mul, type, j ? acc : one, j);
            }
            nvmtl_ab_f(o, "  ret %s %%r\n}\n", type); return;
        }
        nvmtl_ab_f(o, "define internal %s @nvmtl.%s%s(%s %%x0) {\n", type, op, c.sfx, type);
        nvmtl_ab_f(o, "  %%b = call i64 @air.simd_ballot.i64(i1 true)\n  %%m = trunc i64 %%b to i32\n  %%k = call i32 @air.simd_prefix_exclusive_sum.u.i32(i32 1)\n");
        for (int s = 0; s < 5; s++) {   // after step s a thread holds the product of 2^(s+1) ranks up to its own
            nvmtl_ab_f(o, "  %%q%d = sub i32 %%k, %d\n  %%o%d = icmp uge i32 %%k, %d\n  %%g%d = select i1 %%o%d, i32 %%q%d, i32 0\n  %%l%d = call i16 @nvmtl.nth_bit(i32 %%m, i32 %%g%d)\n", s, 1 << s, s, 1 << s, s, s, s, s, s);
            nvmtl_ab_f(o, "  %%y%d = call %s @%s(%s %%x%d, i16 %%l%d)\n  %%z%d = select i1 %%o%d, %s %%y%d, %s %s\n  %%x%d = %s %s %%x%d, %%z%d\n", s, type, fn, type, s, s, s, s, type, s, type, one, s + 1, mul, type, s, s);
        }
        if (c.op == NVMTL_AG_INCL) nvmtl_ab_f(o, "  ret %s %%x5\n}\n", type);
        else if (c.op == NVMTL_AG_EXCL)
            nvmtl_ab_f(o, "  %%y5 = call %s @%s(%s %%x5, i16 %%l0)\n  %%r = select i1 %%o0, %s %%y5, %s %s\n  ret %s %%r\n}\n", type, fn, type, type, type, one, type);
        else nvmtl_ab_f(o, "  %%n = call i32 @air.popcount.i32(i32 %%m)\n  %%e = sub i32 %%n, 1\n  %%t = call i16 @nvmtl.nth_bit(i32 %%m, i32 %%e)\n  %%r = call %s @%s(%s %%x5, i16 %%t)\n  ret %s %%r\n}\n", type, fn, type, type);
        return;
    }
    if (c.op == NVMTL_AG_SROT || c.op == NVMTL_AG_QROT) {
        const int q = c.op == NVMTL_AG_QROT; snprintf(fn, sizeof fn, "air.%s_shuffle_rotate_down.%s", q ? "quad" : "simd", c.sfx);
        snprintf(args, sizeof args, "%s, i16", type); nvmtl_ag_native(decls, body, type, fn, args);
        if (!q) nvmtl_ag_native(decls, body, "i16", "air.get_simdgroup_size.i16", "");
        nvmtl_ab_f(o, "define internal %s @nvmtl.%s%s(%s %%x, i16 %%d) {\n", type, op, c.sfx, type);
        if (!q) nvmtl_ab_f(o, "  %%n = call i16 @air.get_simdgroup_size.i16()\n");
        nvmtl_ab_f(o, "  %%m = sub i16 %s, 1\n  %%e = sub i16 0, %%d\n  %%k = and i16 %%e, %%m\n  %%r = call %s @%s(%s %%x, i16 %%k)\n  ret %s %%r\n}\n", q ? "4" : "%n", type, fn, type, type); return;
    }
    if (c.op == NVMTL_AG_QFIRST) {
        snprintf(fn, sizeof fn, "air.quad_broadcast.%s", c.sfx); snprintf(args, sizeof args, "%s, i16", type); nvmtl_ag_native(decls, body, type, fn, args);
        nvmtl_ab_f(o, "define internal %s @nvmtl.%s%s(%s %%x) {\n  %%r = call %s @%s(%s %%x, i16 0)\n  ret %s %%r\n}\n", type, op, c.sfx, type, type, fn, type, type); return;
    }
    // Memory order, scope and flags are constants Metal requires, so they stay constants at the call: relaxed, device
    if (c.op == NVMTL_AG_XCHG) {
        nvmtl_ag_native(decls, body, "i32", "air.atomic.global.xchg.i32", "ptr addrspace(1), i32, i32, i32, i1");
        nvmtl_ab_f(o, "define internal float @nvmtl.%sf32(ptr addrspace(1) %%p, float %%x, i32 %%o, i32 %%s, i1 %%v) {\n  %%a = bitcast float %%x to i32\n"
                      "  %%b = call i32 @air.atomic.global.xchg.i32(ptr addrspace(1) %%p, i32 %%a, i32 0, i32 2, i1 true)\n  %%r = bitcast i32 %%b to float\n  ret float %%r\n}\n", op); return;
    }
    if (c.op == NVMTL_AG_LOAD) {
        nvmtl_ag_native(decls, body, "i32", "air.atomic.global.load.i32", "ptr addrspace(1), i32, i32, i1");
        nvmtl_ab_f(o, "define internal float @nvmtl.%sf32(ptr addrspace(1) %%p, i32 %%o, i32 %%s, i1 %%v) {\n"
                      "  %%b = call i32 @air.atomic.global.load.i32(ptr addrspace(1) %%p, i32 0, i32 2, i1 true)\n  %%r = bitcast i32 %%b to float\n  ret float %%r\n}\n", op); return;
    }
    if (c.op == NVMTL_AG_STORE) {
        nvmtl_ag_native(decls, body, "void", "air.atomic.global.store.i32", "ptr addrspace(1), i32, i32, i32, i1");
        nvmtl_ab_f(o, "define internal void @nvmtl.%sf32(ptr addrspace(1) %%p, float %%x, i32 %%o, i32 %%s, i1 %%v) {\n  %%a = bitcast float %%x to i32\n"
                      "  call void @air.atomic.global.store.i32(ptr addrspace(1) %%p, i32 %%a, i32 0, i32 2, i1 true)\n  ret void\n}\n", op); return;
    }
    nvmtl_ag_native(decls, body, "i32", "air.atomic.global.cmpxchg.weak.i32", "ptr addrspace(1), ptr, i32, i32, i32, i32, i1");
    nvmtl_ab_f(o, "define internal float @nvmtl.%sf32(ptr addrspace(1) %%p, ptr %%e, float %%x, i32 %%o, i32 %%f, i32 %%s, i1 %%v) {\n  %%t = alloca i32, align 4\n  %%w = load float, ptr %%e, align 4\n"
                  "  %%i = bitcast float %%w to i32\n  store i32 %%i, ptr %%t, align 4\n  %%a = bitcast float %%x to i32\n", op);
    nvmtl_ab_f(o, "  %%b = call i32 @air.atomic.global.cmpxchg.weak.i32(ptr addrspace(1) %%p, ptr %%t, i32 %%a, i32 0, i32 0, i32 2, i1 true)\n  %%n = load i32, ptr %%t, align 4\n"
                  "  %%g = bitcast i32 %%n to float\n  store float %%g, ptr %%e, align 4\n  %%r = bitcast i32 %%b to float\n  ret float %%r\n}\n");
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_air_groups(const char *ll) {
    nvmtl_ab_out defs = { 0 }, decls = { 0 }, o = { 0 }; nvmtl_ag_call c; int found = 0;
    if (!ll) return NULL;
    const int kernel = strstr(ll, "\n!air.kernel = ") != NULL;
    for (const char *p = ll; !found && (p = strstr(p, "\ndeclare ")); p++) {
        const char *e = strchr(p + 1, '\n'), *n = strstr(p, " @air.");
        found = n && (!e || n < e) && nvmtl_ag_parse(n + 6, &c, kernel);
    }
    if (!found) return NULL;
    const char *done = ll;
    for (const char *p = ll; (p = strstr(p, "@air.")); p += 5) {
        if (!nvmtl_ag_parse(p + 5, &c, kernel)) continue;
        const char *l = p; while (l > ll && l[-1] != '\n') l--;
        if (!strncmp(l, "declare ", 8)) { const char *e = strchr(p, '\n'); nvmtl_ab_put(&o, done, (size_t)(l - done)); done = e ? e + 1 : p + strlen(p); }
        else { nvmtl_ab_put(&o, done, (size_t)(p - done)); nvmtl_ab_f(&o, "@nvmtl."); done = p + 5; }
    }
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    for (const char *p = ll; (p = strstr(p, "\ndeclare ")); p++) {
        const char *e = strchr(p + 1, '\n'), *n = strstr(p, " @air.");
        if (n && (!e || n < e) && nvmtl_ag_parse(n + 6, &c, kernel)) nvmtl_ag_need(&defs, &decls, o.p, c);
    }
    if (decls.p) nvmtl_ab_put(&defs, decls.p, decls.n);
    char *at = strstr(o.p, "\nattributes #"), *meta = strstr(o.p, "\n!"); if (!at || (meta && meta < at)) at = meta;
    const size_t head = at ? (size_t)(at + 1 - o.p) : o.n;
    char *out = defs.bad || decls.bad ? NULL : malloc(o.n + defs.n + 2);
    if (out) { memcpy(out, o.p, head); memcpy(out + head, defs.p, defs.n); memcpy(out + head + defs.n, o.p + head, o.n - head + 1); }
    free(o.p); free(defs.p); free(decls.p); return out;
}
