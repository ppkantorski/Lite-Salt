/*
 * Copyright (c) ouncebrew
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

// The game's modules (modules.h): a code region starting with a module's header (the word at +4
// locates MOD0), then its read-only and read-write regions. Every address read is checked against
// the module's extent first. A module whose tables don't check out is left alone.
#include <string.h>
#include <elf.h>
#include <switch/types.h>
#include <switch/result.h>
#include <switch/kernel/svc.h>
#include <kaihen.h>
#include <lite_salt.h>
#include "modules.h"

#define R_AARCH64_ABS64     257
#define R_AARCH64_GLOB_DAT  1025
#define R_AARCH64_JUMP_SLOT 1026

typedef struct { s64 tag; u64 val; } Dyn;

bool inModule(const Module* m, uintptr_t a, u64 len) {
    return a >= m->base && len <= m->end - m->base && a - m->base <= (m->end - m->base) - len;
}

/// Whether the game can read all of a table (a module can have pages nobody can).
static bool canRead(const Module* m, uintptr_t a, u64 len) {
    if (!len || !inModule(m, a, len)) return false;
    for (uintptr_t at = a; at < a + len;) {
        MemoryInfo mi; u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || !(mi.perm & Perm_R)) return false;
        at = mi.addr + mi.size;
    }
    return true;
}

/// How many symbols a DT_GNU_HASH table tells of: the last one of the last chain, or, without
/// chains, the symbols before the hashed ones (what the module takes from others).
static u64 gnuSymbols(const Module* m, uintptr_t at) {
    if (!canRead(m, at, 16)) return 0;
    const u32* h = (const u32*)at;
    const u64 buckets = h[0], first = h[1], bloom = h[2];
    const uintptr_t bucket = at + 16 + bloom * 8, chain = bucket + buckets * 4;
    if (!buckets || !canRead(m, bucket, buckets * 4)) return first;
    u64 last = 0;
    for (u64 i = 0; i < buckets; i++)
        if (((const u32*)bucket)[i] > last) last = ((const u32*)bucket)[i];
    if (last < first) return first;
    for (;; last++) {
        const uintptr_t c = chain + (last - first) * 4;
        if (!inModule(m, c, 4)) return 0;
        if (*(const u32*)c & 1) return last + 1;
    }
}

/// The module's header (MOD0). The word at +4 of the code says where it is; a Switch 2 game's code can
/// be execute-only, which nobody can read: then it is looked for in the read-only data.
static uintptr_t headerOf(const Module* m) {
    if (canRead(m, m->base, 8)) {
        const uintptr_t at = m->base + *(const u32*)(m->base + 4);
        return canRead(m, at, 8) && !memcmp((const void*)at, "MOD0", 4) ? at : 0;
    }
    for (uintptr_t at = m->base; at < m->end;) {
        MemoryInfo mi; u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || !mi.size) return 0;
        const uintptr_t e = mi.addr + mi.size < m->end ? mi.addr + mi.size : m->end;
        if ((mi.perm & Perm_Rw) == Perm_R) {
            for (uintptr_t p = (at + 3) & ~(uintptr_t)3; p + 28 <= e; p += 4) {
                if (*(const u32*)p != 0x30444F4Du) continue;   /* "MOD0" */
                // (its dynamic section: in the module, with a string table among its first entries)
                const uintptr_t dyn = p + (uintptr_t)(s64)*(const s32*)(p + 4);
                if ((dyn & 7) || !canRead(m, dyn, 64 * sizeof(Dyn))) continue;
                for (int i = 0; i < 64 && ((const Dyn*)dyn)[i].tag != DT_NULL; i++)
                    if (((const Dyn*)dyn)[i].tag == DT_STRTAB) return p;
            }
        }
        at = mi.addr + mi.size;
    }
    return 0;
}

/// The module whose code region starts at base, if its header and tables check out.
static bool readModule(uintptr_t base, Module* m) {
    memset(m, 0, sizeof *m);
    m->base = base;
    // Its extent: the regions after the code that belong to it (code, read-only, read-write; the code
    // can be more than one region)
    uintptr_t at = base;
    bool data = false;
    for (int i = 0; i < 64; i++) {
        MemoryInfo mi; u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || mi.addr != at)
            break;
        const u32 type = mi.type & 0xFF;
        if (type != MemType_CodeStatic && type != MemType_CodeMutable)
            break;
        if (!(mi.perm & Perm_X)) data = true;
        else if (data) break;   /* the next module's code */
        at = mi.addr + mi.size;
    }
    m->end = at;
    const uintptr_t mod0 = headerOf(m);
    if (!mod0)
        return false;
    const uintptr_t dyn = mod0 + (uintptr_t)(s64)*(const s32*)(mod0 + 4);
    u64 symtab = 0, strtab = 0, strsz = 0, rela = 0, relasz = 0, jmprel = 0, pltsz = 0, hash = 0, gnu = 0;
    if (!canRead(m, dyn, sizeof(Dyn)))
        return false;
    for (int i = 0; i < 512; i++) {
        const uintptr_t e = dyn + (uintptr_t)i * sizeof(Dyn);
        if (!inModule(m, e, sizeof(Dyn)))
            return false;
        const Dyn* d = (const Dyn*)e;
        if (d->tag == DT_NULL) break;
        switch (d->tag) {
            case DT_SYMTAB:   symtab = d->val; break;
            case DT_STRTAB:   strtab = d->val; break;
            case DT_STRSZ:    strsz  = d->val; break;
            case DT_RELA:     rela   = d->val; break;
            case DT_RELASZ:   relasz = d->val; break;
            case DT_JMPREL:   jmprel = d->val; break;
            case DT_PLTRELSZ: pltsz  = d->val; break;
            case DT_HASH:     hash   = d->val; break;
            case 0x6ffffef5:  gnu    = d->val; break;   /* DT_GNU_HASH */
            default: break;
        }
    }
    // (the dynamic section holds offsets from the module's start: rtld adds it)
    if (!symtab || !strtab || !strsz || !canRead(m, base + strtab, strsz))
        return false;
    m->strs = (const char*)(base + strtab);
    m->strsz = strsz;
    m->syms = (const Sym*)(base + symtab);
    if (rela && relasz && canRead(m, base + rela, relasz)) {
        m->rela = (const Rela*)(base + rela);
        m->nrela = relasz / sizeof(Rela);
    }
    if (jmprel && pltsz && canRead(m, base + jmprel, pltsz)) {
        m->plt = (const Rela*)(base + jmprel);
        m->nplt = pltsz / sizeof(Rela);
    }
    // The symbols' count: only the hash tables say it
    if (hash && canRead(m, base + hash, 8))
        m->nsyms = ((const u32*)(base + hash))[1];         /* nchain: one per symbol */
    else if (gnu)
        m->nsyms = gnuSymbols(m, base + gnu);
    if (!m->nsyms && strtab > symtab)
        m->nsyms = (strtab - symtab) / sizeof(Sym);       /* (the symbols usually end where the names start) */
    if (!m->nsyms) {                                       /* (else those that the links name) */
        for (u64 i = 0; i < m->nrela + m->nplt; i++) {
            const Rela* l = i < m->nrela ? &m->rela[i] : &m->plt[i - m->nrela];
            if ((l->info >> 32) >= m->nsyms) m->nsyms = (l->info >> 32) + 1;
        }
    }
    if (!m->nsyms || !canRead(m, (uintptr_t)m->syms, m->nsyms * sizeof(Sym)))
        return false;
    return true;
}

const char* symName(const Module* m, u64 index) {
    if (index >= m->nsyms) return NULL;
    const u32 off = m->syms[index].name;
    if (off >= m->strsz) return NULL;
    const char* s = m->strs + off;
    if (!memchr(s, 0, m->strsz - off)) return NULL;
    return s;
}

uintptr_t definedLike(const Module* m, const char* part, const char** full) {
    for (u64 i = 1; i < m->nsyms; i++) {
        const Sym* s = &m->syms[i];
        if (!s->shndx || !s->value || (s->info & 0xF) != 2 /* STT_FUNC */) continue;
        const char* n = symName(m, i);
        if (n && strstr(n, part) && inModule(m, m->base + s->value, 4)) {
            *full = n;
            return m->base + s->value;
        }
    }
    return 0;
}

static uintptr_t defined(const Module* m, const char* name, bool variables) {
    for (u64 i = 1; i < m->nsyms; i++) {
        const Sym* s = &m->syms[i];
        if (!s->shndx || !s->value || (!variables && (s->info & 0xF) == 1 /* STT_OBJECT */)) continue;
        const char* n = symName(m, i);
        if (n && !strcmp(n, name) && inModule(m, m->base + s->value, 4))
            return m->base + s->value;
    }
    return 0;
}

uintptr_t definedIn(const Module* m, const char* name)  { return defined(m, name, false); }
uintptr_t definedAny(const Module* m, const char* name) { return defined(m, name, true); }

/// Writes one pointer of the game's. One on a page the game can't write is written through RO.
static bool pointAt(uintptr_t slot, uintptr_t to, Service* ro, KaihenLinkStats* stats) {
    MemoryInfo mi; u32 page;
    if (R_FAILED(svcQueryMemory(&mi, &page, slot)))
        return false;
    if ((mi.perm & Perm_Rw) == Perm_Rw) {
        __atomic_store_n((uintptr_t*)slot, to, __ATOMIC_RELEASE);
        return true;
    }
    // Read-only: through RO, if what is there is still what was read
    if (stats) stats->read_only++;
    if (!ro) return false;
    const KaihenCodeWrite write = { slot, 8, KaihenCodeWriteFlag_CheckExpected };
    const u64 payload[2] = { *(const volatile u64*)slot, to };
    u32 written = 0;
    const Result rc = kaihenWriteCode(ro, &write, 1, payload, sizeof payload, &written);
    if (R_SUCCEEDED(rc) && written == 1) {
        if (stats) stats->through_ro++;
        return true;
    }
    if (stats && !stats->rc) stats->rc = R_FAILED(rc) ? rc : MAKERESULT(Module_Libnx, LibnxError_IoError);
    return false;
}

u32 relink(const Module* m, const char* name, uintptr_t to, Service* ro, KaihenLinkStats* stats) {
    u32 n = 0;
    const Rela* lists[2] = { m->rela, m->plt };
    const u64 counts[2] = { m->nrela, m->nplt };
    for (int l = 0; l < 2; l++) {
        for (u64 i = 0; i < counts[l]; i++) {
            const Rela* r = &lists[l][i];
            const u32 type = (u32)r->info;
            if (type != R_AARCH64_JUMP_SLOT && type != R_AARCH64_GLOB_DAT && type != R_AARCH64_ABS64)
                continue;
            const char* sn = symName(m, r->info >> 32);
            if (!sn || strcmp(sn, name))
                continue;
            const uintptr_t slot = m->base + r->offset;
            if (!inModule(m, slot, 8) || (slot & 7))
                continue;
            if (pointAt(slot, to, ro, stats)) n++;
        }
    }
    if (stats) stats->links += n;
    return n;
}

enum { kMaxModules = 24 };
static Module s_mods[kMaxModules];
static uintptr_t s_plugins[kMaxModules];
static u32 s_modCount, s_pluginCount;

/// Every code region that starts with a module header, but this module's.
static void readModules(void) {
    const uintptr_t self = (uintptr_t)&readModules;
    uintptr_t addr = 0;
    for (int steps = 0; steps < 4096 && s_modCount < kMaxModules && s_pluginCount < kMaxModules; steps++) {
        MemoryInfo mi; u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, addr)) || !mi.size)
            break;
        const u32 type = mi.type & 0xFF;
        if ((type == MemType_CodeStatic || type == MemType_CodeMutable) && (mi.perm & Perm_X) &&
            !(self >= mi.addr && self < mi.addr + mi.size)) {
            Module* m = &s_mods[s_modCount];
            if (readModule(mi.addr, m)) {
                addr = m->end;   /* (its code can be more than one region) */
                const uintptr_t entry = definedIn(m, LITE_SALT_PLUGIN_MAIN);
                if (entry) s_plugins[s_pluginCount++] = entry;
                else s_modCount++;
                continue;
            }
        }
        const uintptr_t next = mi.addr + mi.size;
        if (next <= addr) break;
        addr = next;
    }
}

static void readModulesOnce(void) {
    static bool s_read;
    if (s_read) return;
    s_read = true;
    readModules();
}

u32 gameModules(const Module** out) {
    readModulesOnce();
    *out = s_mods;
    return s_modCount;
}

u32 pluginEntries(const uintptr_t** out) {
    readModulesOnce();
    *out = s_plugins;
    return s_pluginCount;
}

enum { kMaxReplaced = 128 };
static struct { const char* name; uintptr_t to; } s_replaced[kMaxReplaced];
static u32 s_replacedCount;

uintptr_t replacedBy(const char* name) {
    for (u32 i = 0; i < s_replacedCount; i++)
        if (!strcmp(s_replaced[i].name, name)) return s_replaced[i].to;
    return 0;
}

bool setReplaced(const char* name, uintptr_t to) {
    for (u32 i = 0; i < s_replacedCount; i++) {
        if (strcmp(s_replaced[i].name, name)) continue;
        s_replaced[i].to = to;
        return true;
    }
    if (s_replacedCount == kMaxReplaced) return false;
    s_replaced[s_replacedCount].name = name;
    s_replaced[s_replacedCount++].to = to;
    return true;
}
