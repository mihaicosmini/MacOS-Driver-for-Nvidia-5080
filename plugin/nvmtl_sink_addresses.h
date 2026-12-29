#pragma once
// Computes a buffer address again in the block that uses it, for a module the shader compiler would stop on.
//
// Three loops with a `break`, each behind an `if` on the same value, reach the translator as branches it cannot nest.
// It then writes the function as one loop around a switch over its blocks, and a value used outside its block travels
// through a phi at the head of that loop, undefined on the way in:
//     %arrayidx = getelementptr inbounds i8, ptr addrspace(1) %p, i64 %i        ; in one block
//     store i8 %v, ptr addrspace(1) %arrayidx                                    ; in another
//     OpPhi %ptr %undef %entry %arrayidx %continue                               ; what comes out
// For a pointer into a buffer NVK's register allocator can stop there ("called `Option::unwrap()` on a `None` value"),
// and the pipeline is refused; it was seen when the values the branches test are the same for every thread. An integer
// in the same place is fine, so the pointer is made again where it is used:
//     %nvmtl.sink.0 = getelementptr inbounds i8, ptr addrspace(1) %p, i64 %i
//     store i8 %v, ptr addrspace(1) %nvmtl.sink.0
// The operands of an address are available wherever the address is, so the copy is always valid. Only a module whose
// SPIR-V has such a phi is rewritten (nvmtl_spirv_undef_pointer_phi); every other module keeps the translation it has.
#include <stdint.h>
#include "nvmtl_select_guard.h"

// 1 when a phi takes an undefined pointer. `n` is in words.
static int nvmtl_spirv_undef_pointer_phi(const uint32_t *w, size_t n) {
    enum { UNDEF = 1, TYPE_POINTER = 32, FUNCTION = 54, PHI = 245, IS_POINTER = 1, IS_UNDEF = 2 };
    if (!w || n < 5 || w[0] != 0x07230203u || !w[3] || w[3] > 1u << 24) return 0;
    const uint32_t bound = w[3];
    uint8_t *id = NULL; int undefs = 0, found = 0;
    for (size_t i = 5; i < n && !found; ) {
        const uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (!len || len > n - i) break;
        if (op == FUNCTION && !undefs) break;   // the translator writes OpUndef before the first function
        if (op == TYPE_POINTER && len == 4 && w[i + 1] < bound) {
            if (!id && !(id = calloc(bound, 1))) return 0;
            id[w[i + 1]] = IS_POINTER;
        } else if (op == UNDEF && len == 3 && id && w[i + 1] < bound && w[i + 2] < bound && id[w[i + 1]] == IS_POINTER) {
            id[w[i + 2]] = IS_UNDEF; undefs++;
        } else if (op == PHI && undefs) {
            for (uint32_t k = 3; k + 1 < len; k += 2) if (w[i + k] < bound && id[w[i + k]] == IS_UNDEF) found = 1;
        }
        i += len;
    }
    free(id);
    return found;
}

// `  %name = getelementptr|bitcast ... ptr addrspace(N) ...`: an address that can be made again. `def` is past the "= ".
static int nvmtl_sa_address(const char *l, nvmtl_sg_span *name, const char **def) {
    const char *p = l, *e = nvmtl_sg_eol(l), *q;
    if (!nvmtl_sg_lit(&p, "  ") || !nvmtl_sg_local(&p, name) || !nvmtl_sg_lit(&p, " = ")) return 0;
    if (strncmp(p, "getelementptr ", 14) && strncmp(p, "bitcast ptr addrspace(", 22)) return 0;
    if (!(q = strstr(p, "ptr addrspace(")) || q >= e) return 0;
    *def = p; return 1;
}
static int nvmtl_sa_fill(nvmtl_sg_table *t, const char *fn, const char *end) {
    for (const char *l = fn; l < end; ) {
        const char *e = nvmtl_sg_eol(l), *def; nvmtl_sg_span name;
        if (nvmtl_sa_address(l, &name, &def)) {
            if (t->used * 2 >= t->cap) {
                const nvmtl_sg_table old = *t;
                t->cap = old.cap ? old.cap * 2 : 256;
                if (!(t->slot = calloc(t->cap, sizeof *t->slot))) { t->slot = old.slot; t->cap = old.cap; return 0; }
                for (size_t i = 0; i < old.cap; i++) if (old.slot[i].def) *nvmtl_sg_slot(t, old.slot[i].name) = old.slot[i];
                free(old.slot);
            }
            *nvmtl_sg_slot(t, name) = (nvmtl_sg_entry){ name, def }; t->used++;
        }
        l = *e ? e + 1 : e;
    }
    return 1;
}
// The copies made for the block being written: the address and the number of its copy.
typedef struct { const char *def; unsigned id; } nvmtl_sa_copy;
typedef struct { nvmtl_sa_copy *v; size_t n, cap; } nvmtl_sa_copies;
// Writes l..e to `o`. A name of an address made outside `block` becomes its copy; a missing copy is written to `head`,
// after the copies its own operands need.
static void nvmtl_sa_line(const nvmtl_sg_table *t, const char *block, const char *blockEnd, const char *l, const char *e,
                          nvmtl_sg_out *o, nvmtl_sg_out *head, nvmtl_sa_copies *c, unsigned *made, int depth) {
    const char *from = l;
    for (const char *p = l; p < e; ) {
        nvmtl_sg_span s; const char *q = p;
        if (*p == '"') { for (p++; p < e && *p != '"'; ) p++; if (p < e) p++; continue; }
        if (!nvmtl_sg_local(&q, &s)) { p++; continue; }
        p = q;
        const char *def = t->cap ? nvmtl_sg_slot(t, s)->def : NULL;
        if (!def || (def >= block && def < blockEnd)) continue;
        size_t k = 0; while (k < c->n && c->v[k].def != def) k++;
        char name[40];
        if (k == c->n) {
            nvmtl_sg_out made1 = { 0 };
            if (depth > 64) { o->bad = 1; return; }
            nvmtl_sa_line(t, block, blockEnd, def, nvmtl_sg_eol(def), &made1, head, c, made, depth + 1);
            if (c->n == c->cap) {
                const size_t cap = c->cap ? c->cap * 2 : 16; nvmtl_sa_copy *v = realloc(c->v, cap * sizeof *v);
                if (!v) { o->bad = 1; free(made1.p); return; }
                c->v = v; c->cap = cap;
            }
            k = c->n++; c->v[k] = (nvmtl_sa_copy){ def, (*made)++ };
            snprintf(name, sizeof name, "  %%nvmtl.sink.%u = ", c->v[k].id); nvmtl_sg_puts(head, name);
            if (made1.p) nvmtl_sg_puts(head, made1.p);
            nvmtl_sg_puts(head, "\n");
            if (made1.bad) o->bad = 1;
            free(made1.p);
        }
        snprintf(name, sizeof name, "%%nvmtl.sink.%u", c->v[k].id);
        nvmtl_sg_put(o, from, (size_t)(s.p - from)); nvmtl_sg_puts(o, name); from = s.p + s.n;
    }
    nvmtl_sg_put(o, from, (size_t)(e - from));
}
static int nvmtl_sa_label(const char *l, const char *e) {   // `name:` at the start of a line
    const char *p = l;
    if (*p == '"') { for (p++; p < e && *p != '"'; ) p++; return p + 1 < e && p[1] == ':'; }
    while (p < e && nvmtl_sg_name_char((unsigned char)*p)) p++;
    return p > l && p < e && *p == ':';
}
// The rewritten module (malloc'd), or NULL when no address is used outside its block.
static char *nvmtl_sink_addresses(const char *ll) {
    if (!ll || strstr(ll, "%nvmtl.sink.")) return NULL;
    nvmtl_sg_out o = { 0 }; nvmtl_sg_table t = { 0 }; nvmtl_sa_copies c = { 0 }; unsigned made = 0;
    for (const char *l = ll; *l && !o.bad; ) {
        const char *e = nvmtl_sg_eol(l), *next = *e ? e + 1 : e; const int function = !strncmp(l, "define ", 7);
        nvmtl_sg_put(&o, l, (size_t)(next - l)); l = next;
        if (!function) continue;
        const char *end = l; while (*end && *end != '}') { end = nvmtl_sg_eol(end); if (*end) end++; }
        if (t.cap) memset(t.slot, 0, t.cap * sizeof *t.slot);
        t.used = 0;
        if (!nvmtl_sa_fill(&t, l, end)) { o.bad = 1; break; }
        while (l < end && !o.bad) {   // one block: its label, its phis, the copies, the rest
            const char *blockEnd = l, *b = l; int first = 1;
            while (blockEnd < end) {
                const char *le = nvmtl_sg_eol(blockEnd);
                if (!first && nvmtl_sa_label(blockEnd, le)) break;
                if (*blockEnd != '\n') first = 0;
                blockEnd = *le ? le + 1 : le;
            }
            nvmtl_sg_out head = { 0 }, body = { 0 }; int inHead = 1; c.n = 0;
            while (l < blockEnd) {
                const char *le = nvmtl_sg_eol(l), *n = *le ? le + 1 : le, *p = l; nvmtl_sg_span s;
                if (inHead && !(l == le || nvmtl_sa_label(l, le) ||
                    (nvmtl_sg_lit(&p, "  ") && nvmtl_sg_local(&p, &s) && nvmtl_sg_lit(&p, " = phi ")))) inHead = 0;
                if (inHead) nvmtl_sg_put(&o, l, (size_t)(n - l));
                else { nvmtl_sa_line(&t, b, blockEnd, l, le, &body, &head, &c, &made, 0); nvmtl_sg_put(&body, le, (size_t)(n - le)); }
                l = n;
            }
            if (head.p) nvmtl_sg_put(&o, head.p, head.n);
            if (body.p) nvmtl_sg_put(&o, body.p, body.n);
            if (head.bad || body.bad) o.bad = 1;
            free(head.p); free(body.p);
        }
    }
    free(t.slot); free(c.v);
    if (!made || o.bad) { free(o.p); return NULL; }
    return o.p;
}
