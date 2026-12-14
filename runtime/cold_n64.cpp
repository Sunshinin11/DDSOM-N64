// SPDX-License-Identifier: GPL-3.0-only
// Codigo frio do 68000 no N64 (ver cold_n64.h).
#include "cold_n64.h"

#include <cstdio>
#include <cstring>
#include <libdragon.h>

extern "C" void *sbrk_top(int incr); // (libdragon: memoria no topo da RAM, a mesma que o display usa para o z-buffer)

namespace cps2recomp {
void ForgetDispatch(); // (recomp.cpp: esquece o cache de despacho, que pode apontar para o grupo que saiu da vaga)
}

namespace cps2recomp::cold {

uint8_t g_busy[kSlots];

namespace {
    struct Slot {
        int group = -1;
        uint32_t used = 0;
        const NativeCode *table = nullptr;
    };
    Slot g_slot[kSlots];
    uint32_t g_tick = 0;
    pi_addr_t g_index = 0; // cold/index.bin na ROM: (endereco << 8) | grupo de cada bloco frio, em ordem
    uint32_t g_indexCount = 0;
    uint32_t g_loads = 0;

    // (o DragonFS so alinha os arquivos em 2 bytes; io_read precisa de 4)
    uint32_t IndexAt(uint32_t n) {
        const pi_addr_t at = g_index + n * 4;
        if (!(at & 3)) return io_read(at);
        return (io_read(at - 2) << 16) | (io_read(at + 2) >> 16);
    }

    int GroupOf(uint32_t pc) {
        uint32_t lo = 0, hi = g_indexCount;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            const uint32_t v = IndexAt(mid);
            if ((v >> 8) < pc) lo = mid + 1; else hi = mid;
        }
        if (lo < g_indexCount) {
            const uint32_t v = IndexAt(lo);
            if ((v >> 8) == pc) return static_cast<int>(v & 0xFF);
        }
        return -1;
    }

    NativeFn Search(const NativeCode &t, uint32_t pc) {
        size_t lo = 0, hi = t.entryCount;
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (t.addresses[mid] < pc) lo = mid + 1; else hi = mid;
        }
        return lo < t.entryCount && t.addresses[lo] == pc ? t.Fn(lo) : nullptr;
    }
}

void Init() {
    void *arena = sbrk_top(static_cast<int>(kArenaBytes));
    assertf(reinterpret_cast<uintptr_t>(arena) == kArena,
            "DDSOM: area do codigo frio fora do lugar (%p, esperado %08lX): o Expansion Pak esta instalado?", arena,
            static_cast<unsigned long>(kArena));
    g_index = dfs_rom_addr("cold/index.bin");
    g_indexCount = g_index ? static_cast<uint32_t>(dfs_rom_size("cold/index.bin")) / 4 : 0;
    debugf("[DDSOM_COLD] arena=%08lX slots=%lu x %lu bytes, %lu cold blocks in the ROM\n",
           static_cast<unsigned long>(kArena), static_cast<unsigned long>(kSlots), static_cast<unsigned long>(kSlotBytes),
           static_cast<unsigned long>(g_indexCount));
}

NativeFn Loaded(uint32_t pc) {
    for (uint32_t s = 0; s < kSlots; ++s) {
        if (g_slot[s].table) {
            if (const NativeFn fn = Search(*g_slot[s].table, pc)) {
                g_slot[s].used = ++g_tick;
                return fn;
            }
        }
    }
    return nullptr;
}

NativeFn Enter(uint32_t pc) {
    if (!g_indexCount || (pc & 1)) return nullptr;
    if (const NativeFn fn = Loaded(pc)) return fn;
    const int group = GroupOf(pc);
    if (group < 0) return nullptr;
    // a vaga livre ou a usada ha mais tempo, entre as que nao tem codigo rodando agora
    int victim = -1;
    for (uint32_t s = 0; s < kSlots; ++s) {
        if (g_busy[s]) continue;
        if (victim < 0 || g_slot[s].group < 0 || (g_slot[victim].group >= 0 && g_slot[s].used < g_slot[victim].used))
            victim = static_cast<int>(s);
    }
    assertf(victim >= 0, "DDSOM: codigo frio pc=%06lX (grupo %d) sem vaga livre: as duas vagas tem codigo rodando",
            static_cast<unsigned long>(pc), group);
    char name[32];
    snprintf(name, sizeof name, "cold/g%02d_%d.bin", group, victim);
    const pi_addr_t rom = dfs_rom_addr(name);
    const uint32_t size = rom ? static_cast<uint32_t>(dfs_rom_size(name)) : 0;
    assertf(rom && size && size <= kSlotBytes, "DDSOM: grupo de codigo frio %s ausente ou grande demais (%lu)", name,
            static_cast<unsigned long>(size));
    void *dst = reinterpret_cast<void *>(SlotAddress(victim));
    const uint32_t start = TICKS_READ();
    g_slot[victim] = Slot{};
    ForgetDispatch(); // (antes de sobrescrever: nada mais aponta para o grupo antigo)
    data_cache_hit_writeback_invalidate(dst, size);
    dma_read(dst, rom, (size + 1) & ~1u);
    data_cache_hit_invalidate(dst, size);
    inst_cache_hit_invalidate(dst, size);
    const NativeCode *table = *reinterpret_cast<const NativeCode *const *>(dst);
    g_slot[victim] = Slot{group, ++g_tick, table};
    ++g_loads;
    debugf("[DDSOM_COLD] load g%02d -> slot %d (%lu bytes, %lu us) for pc=%06lX, loads=%lu\n", group, victim,
           static_cast<unsigned long>(size), static_cast<unsigned long>(TICKS_TO_US(TICKS_READ() - start)),
           static_cast<unsigned long>(pc), static_cast<unsigned long>(g_loads));
    const NativeFn fn = Search(*table, pc);
    assertf(fn, "DDSOM: grupo frio %d carregado sem o bloco %06lX", group, static_cast<unsigned long>(pc));
    return fn;
}

} // namespace cps2recomp::cold
