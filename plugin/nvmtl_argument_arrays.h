#pragma once
// Arrays of textures in an argument buffer: `struct A { array<texture2d<float>, 64> t; }`, or `texture2d<float> t[64]`.
// The translator gives such a member one descriptor of N images, and only its first element is ever bound, so every other
// element read as 0. A member that is one texture has no such trouble: its handle is read from the buffer, with a run-time
// index too. So the metadata the translator reads describes the array as single textures, one per element:
//     !19 = !{i32 0, i32 32, i32 0, !"array<texture2d<float, sample>, 4>", !"t", !"air.indirect_argument", !20}
// The argument keeps the application's view of it under "nvmtl.struct_type_info", for argument encoders and reflection.
// A member of more than NVMTL_AA_ALL elements gets its first one, which serves every run-time index, and those that the
// entry point reads at a constant index. Arrays of writable textures have no run-time index this way and are left alone
// where the shader uses one.
#include "nvmtl_air_addresses.h"
// The translator also looks for textures in argument buffers only when the module's text names one of the calls that sample,
// gather, read or write a colour texture. A shader that only asks for a size, or only reads depth textures, got 0. Such a
// module gets a comment that names one (nvmtl_argument_calls).
#define NVMTL_AA_ALL 16
#define NVMTL_AA_USED 64

typedef struct { const char *at, *end; char type[256], name[128]; unsigned offset, count, node; int write; } nvmtl_aa_member;
// The constant part of the offset of every texture handle the entry point reads from its argument `param`.
typedef struct { unsigned offset[NVMTL_AA_USED]; int n, dynamic[NVMTL_AA_USED], unknown, untraced; } nvmtl_aa_uses;

static const char *nvmtl_aa_node(const char *ll, unsigned number) { char key[40]; snprintf(key, sizeof key, "\n!%u = !{", number); const char *p = strstr(ll, key); return p ? p + 1 : NULL; }
// The next array of textures in the struct tuple at or behind p (which ends at end).
static int nvmtl_aa_next(const char *ll, const char *p, const char *end, nvmtl_aa_member *m) {
    static const char mark[] = ", !\"air.indirect_argument\", !";
    for (; (p = strstr(p, mark)) && p < end; p += sizeof mark - 1) {
        const char *s = p, *q[4]; int k = 0; while (s > ll && s[-1] != '\n' && k < 4) if (*--s == '"') q[k++] = s;   // name end, name, type end, type
        if (k < 4 || q[3] - ll < 12) continue;
        const char *n = q[3] - 1; for (int c = 0; c < 3 && n; c++) { while (n > ll && n[-1] != '\n' && strncmp(n, "i32 ", 4)) n--; if (strncmp(n, "i32 ", 4)) n = NULL; else if (c < 2) n--; }
        unsigned size, count; int used = 0;
        if (!n || sscanf(n, "i32 %u, i32 %u, i32 %u, !%n", &m->offset, &size, &count, &used) != 3 || n + used != q[3]) continue;
        const char *t = q[3] + 1, *te = q[2];
        if (!strncmp(t, "array<texture", 13) || !strncmp(t, "array<depth", 11)) {
            const char *c = te; while (c > t && c[-1] != ',') c--;
            count = (unsigned)strtoul(c, NULL, 10); t += 6; te = c - 1;
        } else if (strncmp(t, "texture", 7) && strncmp(t, "depth", 5)) continue;
        if (!count || !strncmp(t, "texture_buffer", 14) || te - t >= (long)sizeof m->type || q[0] - q[1] > (long)sizeof m->name) continue;
        snprintf(m->type, sizeof m->type, "%.*s", (int)(te - t), t); snprintf(m->name, sizeof m->name, "%.*s", (int)(q[0] - q[1] - 1), q[1] + 1);
        m->count = count; m->at = n; m->node = (unsigned)atoi(p + sizeof mark - 1); m->end = p + sizeof mark - 1 + strspn(p + sizeof mark - 1, "0123456789");
        m->write = strstr(m->type, "write") != NULL; return 1;
    }
    return 0;
}
static void nvmtl_aa_scan(const char *ll, const char *define, const char *param, nvmtl_aa_uses *u) {
    const char *stop = strstr(define, "\n}"); u->n = u->unknown = u->untraced = 0; if (!stop) { u->unknown = 1; return; }
    nvmtl_ad_drop();
    for (const char *l = strchr(define, '\n') + 1; l < stop; l += strcspn(l, "\n") + 1) {
        const char *eol = l + strcspn(l, "\n"), *c = strstr(l, "call "), *p; char name[256], out[300], number[256];
        if (c && c < eol) { const char *at = strchr(c, '@'); if ((!at || at > eol || strncmp(at, "@air.", 5)) && nvmtl_sa_use(l, eol, param)) u->unknown = 1; continue; }
        if (strncmp(l, "  %", 3) || !(p = nvmtl_sa_name(l + 2, number, sizeof number)) || strncmp(p, " = ", 3)) continue;
        if (!strncmp(p + 3, "phi ptr", 7) || !strncmp(p + 3, "select i1", 9)) { if (nvmtl_sa_use(p, eol, param)) u->unknown = 1; continue; }
        if (strncmp(p, " = load ptr addrspace(1), ptr addrspace(", 40)) continue;
        const int space = p[40] - '0'; if ((space != 1 && space != 2) || !nvmtl_sa_name(p + 43, name, sizeof name)) continue;
        nvmtl_ad_emit em = { { 0 }, 0 }; const int hops = nvmtl_ad_address(ll, define, stop, name, space, &em, out, sizeof out); char root[300];
        snprintf(root, sizeof root, ") %s to i64\n", param);
        if (hops >= 0 && !em.code.bad && em.code.p && strstr(em.code.p, root) && u->n < NVMTL_AA_USED) {
            long long sum = 0; int dynamic = 0;
            for (const char *s = em.code.p; *s; s += strcspn(s, "\n") + 1) {
                const char *a = strstr(s, " = add i64 "), *e = s + strcspn(s, "\n"); if (!a || a > e) continue;
                const char *v = e; while (v[-1] != ' ') v--;
                if (*v == '%') dynamic = 1; else sum += strtoll(v, NULL, 10);
            }
            if (sum >= 0) { u->offset[u->n] = (unsigned)sum; u->dynamic[u->n++] = dynamic; }
        } else if (hops >= 0 && u->n == NVMTL_AA_USED) u->unknown = 1;
        else if (hops < 0) u->untraced = 1;   // maybe from this argument, maybe from memory
        free(em.code.p);
    }
    nvmtl_ad_drop();
}
static int nvmtl_aa_element(const nvmtl_aa_member *m, const nvmtl_aa_uses *u, unsigned e) {
    if (m->count <= NVMTL_AA_ALL || !e) return 1;
    for (int i = 0; i < u->n; i++) if (u->offset[i] == m->offset + e * 8) return 1;
    return 0;
}
static int nvmtl_aa_wanted(const nvmtl_aa_member *m, const nvmtl_aa_uses *u) {
    if (m->count == 1) return 0;
    if (m->count > NVMTL_AA_ALL && u->unknown) return 0;
    if (!m->write) return 1;
    if (m->count > NVMTL_AA_ALL || u->unknown || u->untraced) return 0;
    for (int i = 0; i < u->n; i++) if (u->dynamic[i] && u->offset[i] >= m->offset && u->offset[i] < m->offset + m->count * 8) return 0;
    return 1;
}
// The i-th parameter name of the function on this define line.
static int nvmtl_aa_param(const char *define, unsigned want, char *out, size_t cap) {
    const char *p = strchr(define, '@'); p = p ? strchr(p, '(') : NULL; if (!p) return 0;
    int depth = 0; const char *last = NULL;
    for (p++; *p && *p != '\n'; p++) {
        if (*p == '"') { p = strchr(p + 1, '"'); if (!p) return 0; continue; }
        if (*p == '(' || *p == '[' || *p == '<' || *p == '{') depth++;
        else if (depth && (*p == ')' || *p == ']' || *p == '>' || *p == '}')) depth--;
        else if (*p == '%' && !depth) { last = p; if (p[1] == '"') { p = strchr(p + 2, '"'); if (!p) return 0; } }
        else if (!depth && (*p == ',' || *p == ')')) { if (!want--) return last && nvmtl_sa_name(last, out, cap) != NULL; last = NULL; if (*p == ')') return 0; }
    }
    return 0;
}
// The module with the comment (malloc'd), or NULL when nothing needs it.
static char *nvmtl_argument_calls(const char *ll) {
    static const char *const known[] = { "@air.sample_", "@air.gather_", "@air.read_texture", "@air.write_texture", "@air.write_imageblock_slice_to_texture" };
    static const char note[] = "\n; @air.sample_ is not called, but textures in argument buffers are used\n";
    if (!ll || !strstr(ll, "!\"air.indirect_argument\"") || !strstr(ll, "!\"air.texture\"")) return NULL;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (strstr(ll, known[i])) return NULL;
    for (const char *p = ll; (p = strstr(p, "\ndeclare ")); p++) {
        const char *e = p + 1 + strcspn(p + 1, "\n"), *at = strstr(p + 1, "@air."), *t; if (!at || at > e) continue;
        const char *open = at + strcspn(at, "(\n"); t = strstr(at, "_texture_"); const char *d = strstr(at, "_depth_");
        if (!((t && t < open) || (d && d < open))) continue;
        const size_t n = strlen(ll); char *o = malloc(n + sizeof note); if (!o) return NULL;
        memcpy(o, ll, n); memcpy(o + n, note, sizeof note); return o;
    }
    return NULL;
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_argument_arrays(const char *ll) {
    static const char info[] = "!\"air.struct_type_info\", !";
    if (!ll || !strstr(ll, "!\"air.indirect_argument\"")) return NULL;
    nvmtl_ab_out o = { 0 }, nodes = { 0 }; const char *done = ll; unsigned next = 0; nvmtl_ad_entries entries = { 0 };
    for (const char *def = ll; (def = strstr(def, "\ndefine ")); def++) {
        const char *define = def + 1; if (!nvmtl_ad_entry(ll, define, &entries)) continue;
        // !14 = !{ptr @f, !15, !16}, and !16 lists the arguments
        const char *at = strchr(define, '@'), *e = strchr(at, '('); unsigned list = 0;
        for (size_t i = 0; i < entries.n && !list; i++) if (!strncmp(entries.name[i], at, (size_t)(e - at)) && entries.name[i][e - at] == ',') { unsigned outputs; if (sscanf(entries.name[i] + (e - at), ", !%u, !%u", &outputs, &list) != 2) list = 0; }
        const char *args = list ? nvmtl_aa_node(ll, list) : NULL; if (!args) continue;
        const char *aend = args + strcspn(args, "\n");
        for (const char *a = strchr(args, '{'); a && (a = strchr(a, '!')) && a < aend; a++) {
            const char *arg = nvmtl_aa_node(ll, (unsigned)atoi(a + 1)); if (!arg || arg < done) continue;
            const char *eol = arg + strcspn(arg, "\n"), *s = strstr(arg, info), *role = strstr(arg, "!\"air.indirect_buffer\""); unsigned index;
            if (!s || s > eol || !role || role > eol || sscanf(strchr(arg, '{'), "{i32 %u", &index) != 1) continue;
            const char *tuple = nvmtl_aa_node(ll, (unsigned)atoi(s + sizeof info - 1)); if (!tuple) continue;
            const char *tend = tuple + strcspn(tuple, "\n"), *from = strstr(tuple, "!{"); nvmtl_aa_member m; char param[256]; nvmtl_aa_uses uses; int scanned = 0, made = 0;
            nvmtl_ab_out t = { 0 };
            for (const char *p = from; nvmtl_aa_next(ll, p, tend, &m); p = m.end) {
                const char *node = nvmtl_aa_node(ll, m.node); unsigned location; const char *loc = node ? strstr(node, "!\"air.location_index\", i32 ") : NULL; const char *nend = node ? node + strcspn(node, "\n") : NULL;
                const char *type = node ? strstr(node, "!\"air.arg_type_name\", !\"") : NULL; int used = 0;
                if (!loc || loc > nend || !type || type > nend || sscanf(loc, "!\"air.location_index\", i32 %u, i32 %*u%n", &location, &used) != 1 || type < loc) continue;
                if (!scanned) { scanned = 1; if (nvmtl_aa_param(define, index, param, sizeof param)) nvmtl_aa_scan(ll, define, param, &uses); else { uses.n = uses.untraced = 0; uses.unknown = 1; } }
                if (!nvmtl_aa_wanted(&m, &uses)) continue;
                if (!next) for (const char *n = ll; (n = strstr(n, "\n!")); n += 2) { const unsigned v = (unsigned)strtoul(n + 2, NULL, 10); if (v >= next) next = v + 1; }
                nvmtl_ab_put(&t, from, (size_t)(m.at - from)); from = m.end;
                const char *open = strstr(node, "!{") + 2, *rest = type + 25; rest += strcspn(rest, "\""); int first = 1;
                for (unsigned k = 0; k < m.count; k++) {
                    if (!nvmtl_aa_element(&m, &uses, k)) continue;
                    nvmtl_ab_f(&t, "%si32 %u, i32 8, i32 0, !\"%s\", ", first ? "" : ", ", m.offset + k * 8, m.type); nvmtl_ab_f(&t, "!\"%s\", !\"air.indirect_argument\", !%u", m.name, next); first = 0;
                    nvmtl_ab_f(&nodes, "\n!%u = !{", next++); nvmtl_ab_put(&nodes, open, (size_t)(loc - open)); nvmtl_ab_f(&nodes, "!\"air.location_index\", i32 %u, i32 1", location + k);
                    nvmtl_ab_put(&nodes, loc + used, (size_t)(type - loc - used)); nvmtl_ab_f(&nodes, "!\"air.arg_type_name\", !\"%s", m.type); nvmtl_ab_put(&nodes, rest, (size_t)(nend - rest));
                }
                made = 1;
            }
            if (made) {
                nvmtl_ab_put(&t, from, (size_t)(tend - from)); nvmtl_ab_put(&o, done, (size_t)(s - done));
                nvmtl_ab_f(&o, "!\"nvmtl.struct_type_info\", !%d, %s%u", atoi(s + sizeof info - 1), info, next);
                done = s + sizeof info - 1 + strspn(s + sizeof info - 1, "0123456789");
                nvmtl_ab_f(&nodes, "\n!%u = ", next++); nvmtl_ab_put(&nodes, t.p, t.n); o.bad |= t.bad;
            }
            free(t.p);
        }
    }
    free(entries.name);
    if (!next || !nodes.n) { free(o.p); free(nodes.p); return NULL; }
    const size_t left = strlen(done); size_t keep = left; while (keep && done[keep - 1] == '\n') keep--;
    nvmtl_ab_put(&o, done, keep); nvmtl_ab_put(&o, nodes.p, nodes.n); nvmtl_ab_put(&o, "\n", 1); o.bad |= nodes.bad; free(nodes.p);
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
