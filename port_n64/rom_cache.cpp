// Shadow over Mystara N64: o cache de paginas do programa do 68000 (runtime/cart_n64.h)
#include <libdragon.h>

#include "cart_n64.h"
#include "perf_n64.h"

#include <malloc.h>
#include <new>
#include <cstdlib>
#include <cstring>

namespace cps2recomp {

extern "C" char _gp[];
uint32_t SmallDataIndex() {
    return (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_gp)) - 0x8000u) & 0x1FFFu;
}
void *HotPlace(uint32_t bytes, uint32_t index) {
    uint8_t *block = static_cast<uint8_t *>(memalign(8192, bytes + 8192));
    return block + (index & 0x1FF0u);
}
uint8_t *HotArena() {
    static uint8_t *arena = static_cast<uint8_t *>(HotPlace(kHotArenaBytes, SmallDataIndex() + kHotArenaIndex));
    return arena;
}
static_assert(sizeof(RomCache) <= kHotRomOpcodes - kHotRomData && kHotRomOpcodes + sizeof(RomCache) <= kHotPools,
              "as tabelas dos caches de ROM nao cabem no bloco");
static_assert(kHotArenaIndex + kHotArenaBytes <= kHotStackEnd - 0x6C0, "o bloco quente invade a faixa da pilha");
static_assert(kHotHooks + kHotHookMax * 4 <= kHotArenaBytes, "os enderecos dos ganchos nao cabem no bloco");
RomCache &g_romData = *new (HotArena() + kHotRomData) RomCache();
RomCache &g_romOpcodes = *new (HotArena() + kHotRomOpcodes) RomCache();
RomCache g_romSamples;
PerfCounters g_perf;
namespace {uint64_t invalidateTicks=0,dmaTicks=0;}
void RomCacheReport(){debugf("[DDSOM_DMA_COST] invalidate_us=%llu transfer_us=%llu fills=%lu\n",(unsigned long long)TICKS_TO_US(invalidateTicks),(unsigned long long)TICKS_TO_US(dmaTicks),(unsigned long)(g_romData.misses+g_romOpcodes.misses));}

// (funcao propria: o perfil do ares-64 separa as leituras do cache de ROM das outras)
__attribute__((noinline)) void RomPageDma(void *dst, uint32_t pi, uint32_t n) { dma_read(dst, pi, n); }

const uint8_t *RomCacheFill(RomCache &c, uint32_t address) {
    assertf(c.pi && address < c.size, "DDSOM: leitura fora do programa: %06lX de %06lX", (unsigned long)address, (unsigned long)c.size);
    const uint32_t page = address >> RomCache::kPageBits, slot = c.hand;
    c.hand = slot + 1 == c.slots ? 0 : slot + 1;
    if (c.held[slot]) c.map[c.held[slot] - 1] = nullptr;
    uint8_t *dst = c.data + slot * RomCache::kPage;
    uint32_t begin = TICKS_READ();
    data_cache_hit_invalidate(dst, RomCache::kPage);
    invalidateTicks += uint32_t(TICKS_READ() - begin);
    begin = TICKS_READ();
    RomPageDma(dst, c.pi + page * RomCache::kPage, RomCache::kPage);
    dmaTicks += uint32_t(TICKS_READ() - begin);
    c.held[slot] = page + 1;
    c.map[page] = dst;
    c.misses++;
    return dst + (address & (RomCache::kPage - 1));
}

void RomCacheInit(RomCache &c, uint32_t pi, uint32_t size, unsigned slots) {
    c.pi = pi;
    c.size = size;
    c.slots = slots;
    c.data = static_cast<uint8_t *>(memalign(16, slots * RomCache::kPage));
    c.held = static_cast<uint32_t *>(calloc(slots, sizeof *c.held));
    c.map = static_cast<const uint8_t **>(calloc((size + RomCache::kPage - 1) / RomCache::kPage, sizeof *c.map));
    assertf(c.data && c.held && c.map && pi && size, "DDSOM: sem RAM para o cache do programa");
}

} // namespace cps2recomp
