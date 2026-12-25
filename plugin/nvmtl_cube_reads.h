#pragma once
// read() of a texel from a cube:
//     %1 = tail call { <4 x float>, i8 } @air.read_texture_cube.v4f32(ptr addrspace(1) %x, ptr addrspace(2) %0, <2 x i32> %p, i32 %face, i32 %lod, i32 0)
// Vulkan cannot fetch from a cube view, so the translator samples the middle of the texel instead. It does that with the
// shader's read sampler, which has no descriptor: every read gave 0, or lost the GPU. It also left out the level, and refused
// cube arrays. The same is written out here with a nearest sampler of the module's own. A read_write texture (last operand 3)
// is a storage image, which the translator reads right. It cannot sample a cube of integers, so reads of
// those stay as they were.
#include "nvmtl_air_builtins.h"
#define NVMTL_CR_SAMPLER "@__air_sampler_state.nvmtl_cube"   // the translator knows a sampler by this prefix

// Splits the operands behind "(" at the top-level commas. The number of them, or 0.
static int nvmtl_cr_operands(const char *p, const char **from, size_t *n, int max) {
    int depth = 0, k = 0; const char *s = p;
    for (; *p && *p != '\n'; p++) {
        if (*p == '(' || *p == '<' || *p == '[' || *p == '{') depth++;
        else if (*p == '>' || *p == ']' || *p == '}' || (*p == ')' && depth)) depth--;
        else if (!depth && (*p == ',' || *p == ')')) {
            if (k == max) return 0;
            from[k] = s; n[k++] = (size_t)(p - s); if (*p == ')') return k;
            s = p + 2;
        }
    }
    return 0;
}
// "i32 %name" or "i16 5" as an i32: the value goes to out, with a line of conversion when it needs one.
static int nvmtl_cr_i32(nvmtl_ab_out *o, const char *p, size_t n, const char *tag, int serial, char *out, size_t cap) {
    if (n < 5 || n - 4 >= cap || (strncmp(p, "i32 ", 4) && strncmp(p, "i16 ", 4))) return 0;
    if (p[1] == '3') { snprintf(out, cap, "%.*s", (int)(n - 4), p + 4); return 1; }
    nvmtl_ab_f(o, "  %%nvmtl.cr%d.%s = zext i16 %.*s to i32\n", serial, tag, (int)(n - 4), p + 4);
    snprintf(out, cap, "%%nvmtl.cr%d.%s", serial, tag); return 1;
}
static int nvmtl_cr_seen(const char *a, const char *name) { return a && strstr(a, name) != NULL; }
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_cube_reads(const char *ll) {
    if (!ll || (!strstr(ll, "@air.read_texture_cube") && !strstr(ll, "@air.read_depth_cube"))) return NULL;
    nvmtl_ab_out o = { 0 }, defs = { 0 }; const char *done = ll; int serial = 0;
    for (const char *p = ll; (p = strstr(p, "@air.read_")); p += 10) {
        const int depth = !strncmp(p + 10, "depth_cube", 10); if (!depth && strncmp(p + 10, "texture_cube", 12)) continue;
        const char *l = p, *q = p + (depth ? 20 : 22), *from[9], *kind = depth ? "depth" : "texture"; size_t n[9]; while (l > ll && l[-1] != '\n') l--;
        const int array = !strncmp(q, "_array", 6); if (array) q += 6;
        if (!strncmp(q, ".i16.", 5) || !strncmp(q, ".i32.", 5)) q += 4;
        const char *open = strchr(q, '('), *eq = strstr(l, " = "), *call = eq ? strstr(eq, "call ") : NULL;
        if (*q != '.' || !open || open - q > 24 || strncmp(l, "  %", 3) || !eq || eq > p || !call || call > p) continue;
        if (nvmtl_cr_operands(open + 1, from, n, 9) != 6 + depth + array) continue;
        const int c = 2 + depth, last = 5 + depth + array; const size_t rn = (size_t)(p - call - 5);   // result type and a space
        if (n[last] != 5 || (strncmp(from[last], "i32 0", 5) && strncmp(from[last], "i32 1", 5)) || rn > 60) continue;
        if (n[0] > 300 || n[c] > 200 || (strncmp(from[c], "<2 x i32> ", 10) && strncmp(from[c], "<2 x i16> ", 10))) continue;
        if (!strncmp(q, ".u.", 3) || !strncmp(q, ".s.", 3)) continue;
        nvmtl_ab_out b = { 0 }; char face[128], lod[128], slice[128] = "0"; const int s = ++serial; const char *cube = array ? "cube_array" : "cube";
        if (!nvmtl_cr_i32(&b, from[c + 1], n[c + 1], "f", s, face, sizeof face) || (array && !nvmtl_cr_i32(&b, from[c + 2], n[c + 2], "a", s, slice, sizeof slice))
            || !nvmtl_cr_i32(&b, from[last - 1], n[last - 1], "l", s, lod, sizeof lod)) { free(b.p); continue; }
        // -1..1 across the face, in the middle of the texel
        nvmtl_ab_f(&b, "  %%nvmtl.cr%d.w = call i32 @air.get_width_%s_%s(", s, kind, cube); nvmtl_ab_put(&b, from[0], n[0]);
        nvmtl_ab_f(&b, ", i32 %s)\n  %%nvmtl.cr%d.wf = uitofp i32 %%nvmtl.cr%d.w to float\n", lod, s, s);
        for (int k = 0; k < 2; k++) {
            nvmtl_ab_f(&b, "  %%nvmtl.cr%d.i%d = extractelement ", s, k); nvmtl_ab_put(&b, from[c], n[c]);
            nvmtl_ab_f(&b, ", i32 %d\n  %%nvmtl.cr%d.p%d = uitofp %.3s %%nvmtl.cr%d.i%d to float\n", k, s, k, from[c] + 5, s, k);
            nvmtl_ab_f(&b, "  %%nvmtl.cr%d.d%d = fmul float %%nvmtl.cr%d.p%d, 2.0\n  %%nvmtl.cr%d.m%d = fadd float %%nvmtl.cr%d.d%d, 1.0\n", s, k, s, k, s, k, s, k);
            nvmtl_ab_f(&b, "  %%nvmtl.cr%d.q%d = fdiv float %%nvmtl.cr%d.m%d, %%nvmtl.cr%d.wf\n  %%nvmtl.cr%d.s%d = fsub float %%nvmtl.cr%d.q%d, 1.0\n", s, k, s, k, s, s, k, s, k);
            nvmtl_ab_f(&b, "  %%nvmtl.cr%d.n%d = fneg float %%nvmtl.cr%d.s%d\n", s, k, s, k);
        }
        // the direction per face, as in Metal's and Vulkan's cube tables: s is s0, t is s1
        static const char *const axis[3][6] = { { "1.0", "-1.0", "s0", "s0", "s0", "n0" }, { "n1", "n1", "1.0", "-1.0", "n1", "n1" }, { "n0", "s0", "s1", "n1", "1.0", "-1.0" } };
        for (int k = 0; k < 5; k++) nvmtl_ab_f(&b, "  %%nvmtl.cr%d.e%d = icmp eq i32 %s, %d\n", s, k, face, k);
        for (int a = 0; a < 3; a++) for (int k = 4; k >= 0; k--) {
            char v[2][32]; for (int j = 0; j < 2; j++) { const char *x = axis[a][k + j]; if (*x == 's' || *x == 'n') snprintf(v[j], 32, "%%nvmtl.cr%d.%s", s, x); else snprintf(v[j], 32, "%s", x); }
            if (k < 4) snprintf(v[1], 32, "%%nvmtl.cr%d.x%d%d", s, a, k + 1);
            nvmtl_ab_f(&b, "  %%nvmtl.cr%d.x%d%d = select i1 %%nvmtl.cr%d.e%d, float %s, float %s\n", s, a, k, s, k, v[0], v[1]);
        }
        nvmtl_ab_f(&b, "  %%nvmtl.cr%d.v0 = insertelement <3 x float> undef, float %%nvmtl.cr%d.x00, i32 0\n  %%nvmtl.cr%d.v1 = insertelement <3 x float> %%nvmtl.cr%d.v0, float %%nvmtl.cr%d.x10, i32 1\n", s, s, s, s, s);
        nvmtl_ab_f(&b, "  %%nvmtl.cr%d.v2 = insertelement <3 x float> %%nvmtl.cr%d.v1, float %%nvmtl.cr%d.x20, i32 2\n  %%nvmtl.cr%d.lf = uitofp i32 %s to float\n", s, s, s, s, lod);
        nvmtl_ab_put(&b, l, (size_t)(eq + 3 - l)); nvmtl_ab_f(&b, "call "); nvmtl_ab_put(&b, call + 5, rn);
        nvmtl_ab_f(&b, "@air.sample_%s_%s", kind, cube); nvmtl_ab_put(&b, q, (size_t)(open + 1 - q)); nvmtl_ab_put(&b, from[0], n[0]);
        nvmtl_ab_f(&b, ", ptr addrspace(2) " NVMTL_CR_SAMPLER ", %s<3 x float> %%nvmtl.cr%d.v2, ", depth ? "i32 1, " : "", s);
        if (array) nvmtl_ab_f(&b, "i32 %s, ", slice);
        nvmtl_ab_f(&b, "i1 true, float %%nvmtl.cr%d.lf, float 0.0, i32 0)\n", s);
        char name[96]; snprintf(name, sizeof name, "@air.get_width_%s_%s(", kind, cube);
        char decl[128]; snprintf(decl, sizeof decl, "declare i32 %s", name);
        if (!nvmtl_cr_seen(ll, decl) && !nvmtl_cr_seen(defs.p, name)) nvmtl_ab_f(&defs, "declare i32 %sptr addrspace(1), i32)\n", name);
        snprintf(name, sizeof name, "@air.sample_%s_%s%.*s(", kind, cube, (int)(open - q), q);
        int have = nvmtl_cr_seen(defs.p, name);
        for (const char *d = ll; !have && (d = strstr(d, name)); d++) { const char *z = d; while (z > ll && z[-1] != '\n') z--; have = !strncmp(z, "declare ", 8); }
        if (!have) { nvmtl_ab_f(&defs, "declare "); nvmtl_ab_put(&defs, call + 5, rn); nvmtl_ab_f(&defs, "%sptr addrspace(1), ptr addrspace(2), %s<3 x float>, %si1, float, float, i32)\n", name, depth ? "i32, " : "", array ? "i32, " : ""); }
        if (b.bad) { free(b.p); o.bad = 1; break; }
        nvmtl_ab_put(&o, done, (size_t)(l - done)); nvmtl_ab_put(&o, b.p, b.n); free(b.p);
        const char *e = strchr(p, '\n'); done = e ? e + 1 : p + strlen(p);
    }
    if (!serial || !o.p || o.bad) { free(o.p); free(defs.p); return NULL; }
    nvmtl_ab_put(&o, done, strlen(done));
    // the sampler: what `constexpr sampler(filter::nearest, mip_filter::nearest)` compiles to
    long id = 0; for (const char *m = o.p; m && (m = strstr(m, "\n!")); m += 2) { char *z; const long v = strtol(m + 2, &z, 10); if (z != m + 2 && !strncmp(z, " = ", 3) && v >= id) id = v + 1; }
    nvmtl_ab_f(&defs, NVMTL_CR_SAMPLER " = internal addrspace(2) constant [2 x i64] [i64 34901797601026121, i64 0], align 8\n");
    char *at = strstr(o.p, "\ndefine "), *states = strstr(o.p, "\n!air.sampler_states = !{"), *close = states ? strchr(states, '}') : NULL;
    nvmtl_ab_out r = { 0 };
    if (at) {
        nvmtl_ab_put(&r, o.p, (size_t)(at + 1 - o.p)); nvmtl_ab_put(&r, defs.p, defs.n);
        if (close && close > at) { nvmtl_ab_put(&r, at + 1, (size_t)(close - at - 1)); nvmtl_ab_f(&r, "%s!%ld", close[-1] == '{' ? "" : ", ", id); nvmtl_ab_put(&r, close, strlen(close)); }
        else nvmtl_ab_put(&r, at + 1, strlen(at + 1));
        if (r.n && r.p[r.n - 1] != '\n') nvmtl_ab_f(&r, "\n");
        if (!close) nvmtl_ab_f(&r, "!air.sampler_states = !{!%ld}\n", id);
        nvmtl_ab_f(&r, "!%ld = !{!\"air.sampler_state\", ptr addrspace(2) " NVMTL_CR_SAMPLER "}\n", id);
    }
    free(o.p); free(defs.p); if (!at || r.bad) { free(r.p); return NULL; }
    return r.p;
}
