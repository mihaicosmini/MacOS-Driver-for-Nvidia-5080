#pragma once
// A texture chosen between several arguments when the shader runs, by a branch and by a condition together:
//     %66 = select i1 %65, ptr addrspace(1) %13, ptr addrspace(1) %10
//     %69 = phi ptr addrspace(1) [ %11, %62 ], [ %66, %63 ]
//     %r = tail call { <4 x half>, i8 } @air.sample_texture_2d.v4f16(ptr addrspace(1) %69, ...)
// or by conditions alone, for which Metal's compiler keeps the textures in allocas and selects between those, or between
// their numbers. The translator carries one phi or one select. It refused the shader for a mix, and read 0 through allocas.
// The choice becomes a number, the call runs once per texture (such calls only read) and the number selects the result. A
// texture that does not come from arguments only is left as it was.
#include "nvmtl_air_addresses.h"
#define NVMTL_TC_LEAVES 8

typedef struct { char name[256], type[64]; int serial; } nvmtl_tc_result;
typedef struct { const char *define, *stop; nvmtl_ad_set nodes, dead, leaves; } nvmtl_tc_function;   // nodes: phis and selects; dead: every value on the way

static int nvmtl_tc_type(const char *p, const char **behind) {   // the types a texture travels in
    static const char *const type[] = { "ptr addrspace(1) ", "i64 ", "ptr " };
    for (int i = 0; i < 3; i++) if (!strncmp(p, type[i], strlen(type[i]))) { *behind = p + strlen(type[i]); return i + 1; }
    return 0;
}
// The next value of the phi or select whose text behind the name is d; *p starts at NULL. 0 at the end, -1 for anything else.
static int nvmtl_tc_value(const char *d, const char **p, char *out) {
    const char *s = *p, *v; const int phi = *d == 'p';
    if (phi) {
        if (!s) { if (!nvmtl_tc_type(d + 4, &s)) return -1; } else { while (*s == ',' || *s == ' ') s++; if (*s != '[') return 0; }
        if (strncmp(s, "[ ", 2) || !(v = nvmtl_sa_name(s + 2, out, 256)) || !(s = strchr(v, ']'))) return -1;
        *p = s + 1; return 1;
    }
    if (!s) s = d + 10 + strcspn(d + 10, ",\n"); else if (*s != ',') return 0;
    if (strncmp(s, ", ", 2) || !nvmtl_tc_type(s + 2, &v)) return *p && *s == ',' && s[2] == '!' ? 0 : -1;
    if (!(v = nvmtl_sa_name(v, out, 256))) return -1;
    *p = v; return 1;
}
// Follows `name` through conversions, loads and allocas to an argument, a phi or a select, whose name is left in it. The
// text behind the name for a phi or select, "" for an argument, NULL for anything else.
static const char *nvmtl_tc_follow(nvmtl_tc_function *f, char *name) {
    for (int hops = 0; hops < 32; hops++) {
        const char *d = nvmtl_ad_def(f->define, f->stop, name), *v = NULL, *e;
        if (!d) { const char *e1 = f->define + strcspn(f->define, "\n"), *u = nvmtl_sa_use(f->define, e1, name); return u ? "" : NULL; }
        if (!nvmtl_ad_push(&f->dead, name)) return NULL;
        if (!strncmp(d, "phi ", 4) || !strncmp(d, "select i1 ", 10)) return d;
        e = d + strcspn(d, "\n");
        if (!strncmp(d, "inttoptr i64 ", 13)) v = d + 13;
        else if (!strncmp(d, "ptrtoint ptr addrspace(1) ", 26)) v = d + 26;
        else if (!strncmp(d, "bitcast ptr ", 12)) v = d + (strncmp(d + 12, "addrspace(1) ", 13) ? 12 : 25);
        else if (!strncmp(d, "load i64, ptr ", 14)) v = d + 14;
        else if (!strncmp(d, "load ptr addrspace(1), ptr ", 27)) v = d + 27;
        else if (!strncmp(d, "alloca ptr addrspace(1)", 23)) {   // written once
            char want[300]; const int n = snprintf(want, sizeof want, ", ptr %s", name);
            for (const char *s = strchr(f->define, '\n'); (s = nvmtl_sa_use(s, f->stop, name)); s += strlen(name)) {
                const char *l = s; while (l[-1] != '\n') l--;
                if (strncmp(l, "  store ", 8)) { if (strstr(l, "call void @") && strstr(l, "call void @") < s && !strstr(l, "@llvm.lifetime.")) return NULL; continue; }
                if (v || strncmp(l + 8, "ptr addrspace(1) ", 17) || strncmp(s - 6, want, (size_t)n)) return NULL;
                v = l + 25;
            }
        }
        if (!v || v > e + 65536 || !nvmtl_sa_name(v, name, 256)) return NULL;
    }
    return NULL;
}
// The arguments `name` can be, as a set of bits of f->leaves; *depth counts the phis and selects. 0: something else.
static unsigned nvmtl_tc_tree(nvmtl_tc_function *f, const char *start, int *depth, int *memory) {
    nvmtl_ad_set todo = { 0 }; unsigned bits = 0; int good = nvmtl_ad_push(&todo, start);
    for (int i = 0; good && i < todo.n; i++) {
        char name[256]; snprintf(name, sizeof name, "%s", todo.name[i]); const char *d = nvmtl_tc_follow(f, name), *p = NULL; int r;
        if (!d) good = 0;
        else if (!*d) { good = nvmtl_ad_push(&f->leaves, name) && f->leaves.n <= 32; if (good) bits |= 1u << nvmtl_ad_find(&f->leaves, name); }
        else {
            if (i && nvmtl_ad_find(&todo, name) >= 0 && nvmtl_ad_find(&todo, name) < i) continue;
            ++*depth; good = nvmtl_ad_push(&f->nodes, name); const char *behind; *memory |= nvmtl_tc_type(*d == 'p' ? d + 4 : d + 12 + strcspn(d + 10, ",\n"), &behind) != 1;
            while (good && (r = nvmtl_tc_value(d, &p, name))) good = r > 0 && nvmtl_ad_push(&todo, name);
        }
    }
    free(todo.name); return good ? bits : 0;
}
static void nvmtl_tc_index(nvmtl_ab_out *o, nvmtl_tc_function *f, const char *value) {
    char name[256]; snprintf(name, sizeof name, "%s", value); const char *d = nvmtl_tc_follow(f, name);
    if (!d) o->bad = 1; else if (*d) nvmtl_ab_f(o, "%%nvmtl.tc.%s", name + 1); else nvmtl_ab_f(o, "%d", nvmtl_ad_find(&f->leaves, name));
}
// The call on this line that reads a texture, given as its first argument: the argument, its name in `name`; NULL otherwise.
static const char *nvmtl_tc_call(const char *l, const char *eol, char *result, char *name) {
    const char *p = strncmp(l, "  %", 3) ? NULL : nvmtl_sa_name(l + 2, result, 256); if (!p || strncmp(p, " = ", 3)) return NULL;
    const char *c = !strncmp(p + 3, "tail call ", 10) ? p + 13 : !strncmp(p + 3, "call ", 5) ? p + 8 : NULL, *at = c ? strstr(c, " @air.") : NULL;
    if (!at || at > eol || (strncmp(at + 6, "sample_", 7) && strncmp(at + 6, "read_", 5) && strncmp(at + 6, "gather_", 7) && strncmp(at + 6, "get_", 4))) return NULL;
    const char *a = strchr(at, '('), *q; if (!a || strncmp(a, "(ptr addrspace(1) ", 18) || a > eol) return NULL;
    for (q = a + 18; *q != '%' && *q != ',' && *q != '\n'; q++) { }
    return *q == '%' && (a = nvmtl_sa_name(q, name, 256)) && (*a == ',' || *a == ')') && !nvmtl_sa_use(a, eol, name) ? q : NULL;
}
static int nvmtl_tc_last(unsigned bits) { int k = 31; while (!(bits >> k & 1)) k--; return k; }
// %name = the result of the call for the chosen texture, from %nvmtl.tu<serial>.<k>
static void nvmtl_tc_select(nvmtl_ab_out *o, const char *name, const char *type, int from, int conditions, unsigned bits) {
    int before = -1, first = 1; const int last = nvmtl_tc_last(bits);
    for (int k = 0; k <= last; k++) {
        if (!(bits >> k & 1)) continue;
        if (before >= 0) {
            nvmtl_ab_f(o, "  "); if (k == last) nvmtl_ab_f(o, "%s", name); else nvmtl_ab_f(o, "%%nvmtl.tu%d.s%d", from, k);
            nvmtl_ab_f(o, " = select i1 %%nvmtl.tu%d.c%d, %s %%nvmtl.tu%d.%d, %s %%nvmtl.tu%d.%s%d\n", conditions, k, type, from, k, type, from, first ? "" : "s", before); first = 0;
        }
        before = k;
    }
}
typedef struct { const char *line; unsigned bits; } nvmtl_tc_site;
static int nvmtl_tc_emit(nvmtl_tc_function *f, const nvmtl_tc_site *site, int sites, nvmtl_ab_out *o, int *serial) {
    nvmtl_tc_result *split = calloc(64, sizeof *split); unsigned splitbits[64]; int n = 0, good = split != NULL, at = 0, removable = 1; const char *done = f->define; char name[256], value[256];
    // The values the choice went through go away when only the choice used them
    for (int i = 0; i < f->dead.n && removable; i++)
        for (const char *u = strchr(f->define, '\n'); removable && (u = nvmtl_sa_use(u, f->stop, f->dead.name[i])); u += strlen(f->dead.name[i])) {
            const char *l = u, *p; while (l[-1] != '\n') l--;
            int known = !strncmp(l, "  store ", 8) || strstr(l, "@llvm.lifetime."); for (int s = 0; s < sites; s++) known |= site[s].line == l;
            if (!strncmp(l, "  store ", 8)) for (const char *e = l + strcspn(l, "\n"); known && !nvmtl_sa_use(l + 25, e, f->dead.name[i]); ) known = 0;
            if (!known) { p = strncmp(l, "  %", 3) ? NULL : nvmtl_sa_name(l + 2, value, sizeof value); known = p && nvmtl_ad_find(&f->dead, value) >= 0; }
            removable &= known;
        }
    for (const char *l = strchr(f->define, '\n') + 1, *next; good && l < f->stop; l = next) {
        const char *eol = l + strcspn(l, "\n"), *p; next = eol + 1;
        const int named = !strncmp(l, "  %", 3) && (p = nvmtl_sa_name(l + 2, name, sizeof name)) && !strncmp(p, " = ", 3);
        if (at < sites && l == site[at].line) {
            char result[256]; const char *use = nvmtl_tc_call(l, eol, result, value), *text = strstr(l, " = ") + 3, *c = text + (*text == 't' ? 10 : 5), *e = strstr(c, " @air."); char type[64]; const int s = ++*serial; const unsigned bits = site[at++].bits;
            if (e - c >= (long)sizeof type || !strncmp(c, "void", 4) || (*c != '{' && *c != '<' && memchr(c, ' ', (size_t)(e - c)))) { good = 0; break; }
            memcpy(type, c, (size_t)(e - c)); type[e - c] = 0; nvmtl_ab_put(o, done, (size_t)(l - done)); done = next;
            for (int k = 0, first = 1; k < 32; k++) if (bits >> k & 1) { if (!first) { nvmtl_ab_f(o, "  %%nvmtl.tu%d.c%d = icmp eq i32 ", s, k); nvmtl_tc_index(o, f, value); nvmtl_ab_f(o, ", %d\n", k); } first = 0; }
            for (int k = 0; k < 32; k++) if (bits >> k & 1) {
                nvmtl_ab_f(o, "  %%nvmtl.tu%d.%d = ", s, k); nvmtl_ab_put(o, text, (size_t)(use - text)); nvmtl_ab_f(o, "%s", f->leaves.name[k]);
                const char *rest = use + strlen(value); nvmtl_ab_put(o, rest, (size_t)(next - rest));
            }
            if (*type != '{') { nvmtl_tc_select(o, result, type, s, s, bits); continue; }
            if (n == 64) { good = 0; break; }
            snprintf(split[n].name, sizeof split->name, "%s", result); snprintf(split[n].type, sizeof split->type, "%s", type); splitbits[n] = bits; split[n++].serial = s; continue;
        }
        if (named && nvmtl_ad_find(&f->nodes, name) >= 0) {
            const char *d = p + 3, *q = NULL; int first = 1; nvmtl_ab_put(o, done, (size_t)((removable ? l : next) - done)); done = next;
            nvmtl_ab_f(o, "  %%nvmtl.tc.%s = ", name + 1); if (*d == 'p') nvmtl_ab_f(o, "phi i32 "); else nvmtl_ab_put(o, d, 10 + strcspn(d + 10, ","));
            for (; nvmtl_tc_value(d, &q, value) > 0; first = 0) {
                if (*d != 'p') { nvmtl_ab_f(o, ", i32 "); nvmtl_tc_index(o, f, value); continue; }
                const char *b = q; while (*b != '%' || b[-1] != ' ' || b[-2] != ',') b--;
                nvmtl_ab_f(o, "%s[ ", first ? "" : ", "); nvmtl_tc_index(o, f, value); nvmtl_ab_f(o, ", "); nvmtl_ab_put(o, b, (size_t)(q - b));
            }
            nvmtl_ab_f(o, "\n"); continue;
        }
        if (removable && named && nvmtl_ad_find(&f->dead, name) >= 0) { nvmtl_ab_put(o, done, (size_t)(l - done)); done = next; continue; }
        if (removable && (!strncmp(l, "  store ptr addrspace(1) ", 25) || strstr(l, "@llvm.lifetime."))) {
            const char *v = strchr(l + 25, '%'); int gone = 0; if (v && v < eol) for (int i = 0; i < f->dead.n; i++) gone |= nvmtl_sa_use(l, eol, f->dead.name[i]) != NULL;
            if (gone) { nvmtl_ab_put(o, done, (size_t)(l - done)); done = next; continue; }
        }
        for (int i = 0; i < n && good; i++) {
            if (!nvmtl_sa_use(l, eol, split[i].name)) continue;
            char want[400], type[64], *e; const int w = snprintf(want, sizeof want, "extractvalue %s %s, ", split[i].type, split[i].name); const char *d = named ? p + 3 : "";
            if (w >= (int)sizeof want || strncmp(d, want, (size_t)w)) { good = 0; break; }
            const long j = strtol(d + w, &e, 10); if ((e != eol && *e != ',') || !nvmtl_sa_element(split[i].type, split[i].type + strlen(split[i].type), j, type, sizeof type)) { good = 0; break; }
            nvmtl_ab_put(o, done, (size_t)(l - done)); done = next; const int s = ++*serial;
            for (int k = 0; k < 32; k++) if (splitbits[i] >> k & 1) nvmtl_ab_f(o, "  %%nvmtl.tu%d.%d = extractvalue %s %%nvmtl.tu%d.%d, %ld\n", s, k, split[i].type, split[i].serial, k, j);
            nvmtl_tc_select(o, name, type, s, split[i].serial, splitbits[i]); break;
        }
    }
    free(split); nvmtl_ab_put(o, done, (size_t)(f->stop - done)); return good && !o->bad;
}
// The rewritten module (malloc'd), or NULL when nothing needs it.
static char *nvmtl_texture_choice(const char *ll) {
    if (!ll || !strstr(ll, "!\"air.texture\"") || (!strstr(ll, " = phi ptr addrspace(1) ") && !strstr(ll, ", ptr addrspace(1) %") && !strstr(ll, " = inttoptr i64 "))) return NULL;
    enum { SITES = 256 }; nvmtl_tc_site *site = malloc(SITES * sizeof *site); nvmtl_ab_out o = { 0 }; const char *done = ll; int serial = 0, made = 0; if (!site) return NULL;
    for (const char *define = !strncmp(ll, "define ", 7) ? ll : strstr(ll, "\ndefine "); define; define = strstr(define, "\ndefine ")) {
        if (*define == '\n') define++;
        const char *stop = strstr(define, "\n}"); if (!stop) break;
        nvmtl_tc_function f = { define, stop + 1, { 0 }, { 0 }, { 0 } }; int sites = 0, good = 1;
        for (const char *c = define; good && (c = strstr(c, " @air.")) && c < f.stop; c++) {
            const char *l = c; while (l[-1] != '\n') l--;
            char result[256], name[256]; if (!nvmtl_tc_call(l, l + strcspn(l, "\n"), result, name)) continue;
            const char *d = nvmtl_ad_def(define, f.stop, name); if (!d || (strncmp(d, "phi ", 4) && strncmp(d, "select ", 7) && strncmp(d, "inttoptr ", 9) && strncmp(d, "load ptr addrspace(1), ptr %", 28))) continue;
            // looked at alone first: a choice the translator knows, or one that is not between arguments, adds nothing
            nvmtl_tc_function one = { define, f.stop, { 0 }, { 0 }, { 0 } }; int depth = 0, memory = 0, count = 0; unsigned bits = nvmtl_tc_tree(&one, name, &depth, &memory);
            for (unsigned b = bits; b; b &= b - 1) count++;
            free(one.nodes.name); free(one.dead.name); free(one.leaves.name);
            if (count < 2 || count > NVMTL_TC_LEAVES || (depth < 2 && !memory)) continue;
            if (sites == SITES || !(bits = nvmtl_tc_tree(&f, name, &depth, &memory))) good = 0; else site[sites++] = (nvmtl_tc_site){ l, bits };
        }
        nvmtl_ab_out body = { 0 }; const int was = serial;
        if (good && sites && nvmtl_tc_emit(&f, site, sites, &body, &serial)) { nvmtl_ab_put(&o, done, (size_t)(define - done)); nvmtl_ab_put(&o, body.p, body.n); done = f.stop; made++; } else serial = was;
        free(body.p); free(f.nodes.name); free(f.dead.name); free(f.leaves.name); define = stop;
    }
    free(site); nvmtl_ad_drop();
    if (!made) { free(o.p); return NULL; }
    nvmtl_ab_put(&o, done, strlen(done));
    if (o.bad) { free(o.p); return NULL; }
    return o.p;
}
