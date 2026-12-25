#pragma once
// Small queries the translator refuses although it has the same thing under another name.
//
// get_array_size of depth2d_array and depthcube_array     the texture2d_array and texturecube_array query: the descriptor is
//     the same. The operand is a texture, which cannot go through a function, so the name is replaced at the call
// simd_active_threads_mask     a ballot of true
// simd_vote::all, simd_vote::any     the mask equals the active threads, the mask is not 0
#include "nvmtl_air_builtins.h"

static const char *const NVMTL_AQ[][2] = {
    { "get_array_size_depth_2d_array(", "@air.get_array_size_texture_2d_array(" }, { "get_array_size_depth_cube_array(", "@air.get_array_size_texture_cube_array(" },
    { "simd_active_threads_mask.i64(", "@nvmtl.simd_active_threads_mask.i64(" }, { "simd_vote_all.i64(", "@nvmtl.simd_vote_all.i64(" }, { "simd_vote_any.i64(", "@nvmtl.simd_vote_any.i64(" },
};
static int nvmtl_aq_declared(const char *ll, const char *call) {
    for (const char *p = ll; (p = strstr(p, call)); p++) { const char *l = p; while (l > ll && l[-1] != '\n') l--; if (!strncmp(l, "declare ", 8)) return 1; }
    return 0;
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_air_queries(const char *ll) {
    nvmtl_ab_out o = { 0 }, defs = { 0 }; int used[5] = { 0 }; const char *done = ll;
    if (!ll) return NULL;
    for (const char *p = ll; (p = strstr(p, "@air.")); p += 5) {
        int k = 0; while (k < 5 && strncmp(p + 5, NVMTL_AQ[k][0], strlen(NVMTL_AQ[k][0]))) k++;
        if (k == 5) continue;
        const char *l = p; while (l > ll && l[-1] != '\n') l--;
        used[k] = 1;
        if (!strncmp(l, "declare ", 8)) { const char *e = strchr(p, '\n'); nvmtl_ab_put(&o, done, (size_t)(l - done)); done = e ? e + 1 : p + strlen(p); }
        else { nvmtl_ab_put(&o, done, (size_t)(p - done)); nvmtl_ab_f(&o, "%s", NVMTL_AQ[k][1]); done = p + 5 + strlen(NVMTL_AQ[k][0]); }
    }
    if (!o.p && done == ll) return NULL;
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    for (int k = 0; k < 2; k++) if (used[k] && !nvmtl_aq_declared(o.p, NVMTL_AQ[k][1])) nvmtl_ab_f(&defs, "declare i32 %sptr addrspace(1))\n", NVMTL_AQ[k][1]);
    if ((used[2] || used[3]) && !nvmtl_aq_declared(o.p, "@air.simd_ballot.i64(")) nvmtl_ab_f(&defs, "declare i64 @air.simd_ballot.i64(i1)\n");
    if (used[2]) nvmtl_ab_f(&defs, "define internal i64 @nvmtl.simd_active_threads_mask.i64() {\n  %%r = call i64 @air.simd_ballot.i64(i1 true)\n  ret i64 %%r\n}\n");
    if (used[3]) nvmtl_ab_f(&defs, "define internal i1 @nvmtl.simd_vote_all.i64(i64 %%m) {\n  %%a = call i64 @air.simd_ballot.i64(i1 true)\n  %%r = icmp eq i64 %%m, %%a\n  ret i1 %%r\n}\n");
    if (used[4]) nvmtl_ab_f(&defs, "define internal i1 @nvmtl.simd_vote_any.i64(i64 %%m) {\n  %%r = icmp ne i64 %%m, 0\n  ret i1 %%r\n}\n");
    if (!defs.p) return o.p;
    char *at = strstr(o.p, "\nattributes #"), *meta = strstr(o.p, "\n!"); if (!at || (meta && meta < at)) at = meta;
    const size_t head = at ? (size_t)(at + 1 - o.p) : o.n;
    char *out = defs.bad ? NULL : malloc(o.n + defs.n + 2);
    if (out) { memcpy(out, o.p, head); memcpy(out + head, defs.p, defs.n); memcpy(out + head + defs.n, o.p + head, o.n - head + 1); }
    free(o.p); free(defs.p); return out;
}
