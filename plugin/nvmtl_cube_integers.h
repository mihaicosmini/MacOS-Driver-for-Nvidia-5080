#pragma once
// A cube of integers sampled with a sampler written in the shader:
//     %1 = tail call <4 x i32> @air.sample_texture_cube.u.v4i32(ptr addrspace(1) %x, ptr addrspace(2) @__air_sampler_state.58, <3 x float> %d, i1 true, float %l, i32 0)
// The translator makes a fetch of such a sample, which Vulkan does not have for cubes, and refuses the whole shader. Chrome's
// stencil blits from a cube face (blitStencilFS, blitDepthStencilFS, blitStencilToBufferCS of ANGLE) are made like this.
// The card returns the texel's bits whatever type the shader declares, so the sample is made as float and its bits taken back.
// A sampler that is an argument goes another way in the translator, which is right; those calls stay as they were.
// Not covered: a texture that is also read, or asked for its size, in the same function. The translator then types it as
// integers all the same, and refuses it as before.
#include "nvmtl_air_builtins.h"

// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_cube_integers(const char *ll) {
    static const char NAME[] = "@air.sample_texture_cube", SAMPLER[] = ", ptr addrspace(2) ";
    if (!ll || !strstr(ll, NAME)) return NULL;
    nvmtl_ab_out o = { 0 }, defs = { 0 }; const char *done = ll; int serial = 0;
    for (const char *p = ll; (p = strstr(p, NAME)); p += sizeof NAME - 1) {
        const char *q = p + sizeof NAME - 1, *l = p, *end = strchr(p, '\n'); while (l > ll && l[-1] != '\n') l--;
        const int array = !strncmp(q, "_array", 6); if (array) q += 6;
        if (strncmp(q, ".u.v4i", 6) && strncmp(q, ".s.v4i", 6)) continue;
        const int bits = !strncmp(q + 6, "32(", 3) ? 32 : !strncmp(q + 6, "16(", 3) ? 16 : 0; const char *args = q + 8;
        if (!bits || !end || strncmp(l, "  %", 3)) continue;
        // the sampler: the second operand, one of the module's own
        const char *s = strstr(args, SAMPLER), *comma = s ? strchr(s + 2, ',') : NULL, *g = s ? strstr(s, "@__air_sampler_state") : NULL;
        if (!comma || comma > end || !g || g > comma) continue;
        const char *eq = strstr(l, " = "), *call = eq ? strstr(eq, "call ") : NULL; if (!call || call > p || eq - l > 200) continue;
        char from[32], plain[40], pair[48]; snprintf(from, sizeof from, "<4 x i%d>", bits); snprintf(plain, sizeof plain, "%s ", from); snprintf(pair, sizeof pair, "{ %s, i8 } ", from);
        const size_t rn = (size_t)(p - call - 5); const int sparse = rn == strlen(pair) && !strncmp(call + 5, pair, rn);   // newer compilers return a residency code too
        if (!sparse && (rn != strlen(plain) || strncmp(call + 5, plain, rn))) continue;
        const char *ret = sparse ? "{ <4 x float>, i8 }" : "<4 x float>"; const int k = ++serial, vn = (int)(eq - l - 2); const char *v = l + 2;
        char name[64]; snprintf(name, sizeof name, "%s%s.v4f32(", NAME, array ? "_array" : "");
        nvmtl_ab_put(&o, done, (size_t)(l - done)); nvmtl_ab_f(&o, "  %%nvmtl.ci%d = ", k); nvmtl_ab_put(&o, eq + 3, (size_t)(call + 5 - eq - 3)); nvmtl_ab_f(&o, "%s %s", ret, name); nvmtl_ab_put(&o, args + 1, (size_t)(end + 1 - args - 1));
        if (sparse) nvmtl_ab_f(&o, "  %%nvmtl.ci%d.f = extractvalue %s %%nvmtl.ci%d, 0\n  %%nvmtl.ci%d.r = extractvalue %s %%nvmtl.ci%d, 1\n", k, ret, k, k, ret, k);
        const char *last = sparse ? ".v" : NULL; char out[256]; if (last) snprintf(out, sizeof out, "%%nvmtl.ci%d.v", k); else snprintf(out, sizeof out, "%.*s", vn, v);
        if (bits == 16) nvmtl_ab_f(&o, "  %%nvmtl.ci%d.w = bitcast <4 x float> %%nvmtl.ci%d%s to <4 x i32>\n  %s = trunc <4 x i32> %%nvmtl.ci%d.w to <4 x i16>\n", k, k, sparse ? ".f" : "", out, k);
        else nvmtl_ab_f(&o, "  %s = bitcast <4 x float> %%nvmtl.ci%d%s to <4 x i32>\n", out, k, sparse ? ".f" : "");
        if (sparse) nvmtl_ab_f(&o, "  %%nvmtl.ci%d.p = insertvalue { %s, i8 } undef, %s %s, 0\n  %.*s = insertvalue { %s, i8 } %%nvmtl.ci%d.p, i8 %%nvmtl.ci%d.r, 1\n", k, from, from, out, vn, v, from, k, k);
        done = end + 1;
        char decl[128]; snprintf(decl, sizeof decl, "declare %s %s", ret, name);
        if (!strstr(ll, decl) && !(defs.p && strstr(defs.p, decl))) nvmtl_ab_f(&defs, "%sptr addrspace(1), ptr addrspace(2), <3 x float>, %si1, float, %si32)\n", decl, array ? "i32, " : "", sparse ? "float, " : "");
    }
    if (!serial || o.bad || defs.bad) { free(o.p); free(defs.p); return NULL; }
    nvmtl_ab_put(&o, done, strlen(done)); const char *at = strstr(o.p, "\ndefine "); nvmtl_ab_out r = { 0 };
    if (at) { nvmtl_ab_put(&r, o.p, (size_t)(at + 1 - o.p)); if (defs.p) nvmtl_ab_put(&r, defs.p, defs.n); nvmtl_ab_put(&r, at + 1, strlen(at + 1)); }
    free(o.p); free(defs.p); if (!at || r.bad) { free(r.p); return NULL; }
    return r.p;
}
