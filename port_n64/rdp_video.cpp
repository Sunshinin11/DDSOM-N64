// Shadow over Mystara N64: desenha o estado do video CPS-2 com o RDP (camadas de scroll e objetos como retangulos
// texturizados CI4), lendo direto a placa nativa (board.h): os mapas de tiles, a lista de objetos e a paleta que o
// jogo montou. As regras de camadas, prioridade e enderecos sao as do hardware (as mesmas de video/video.cpp).
#include <libdragon.h>

#include "rdp_video.h"
#include "board.h"
#include "run_options.h"
#define DDSOM_NO_ACCESS_MACROS // (tem um W16 proprio; nao le memoria do 68000)
#include "native.h"
#ifdef CPS2RECOMP_N64
#include "audio.h"
#endif

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <new>
#include <array>

#ifdef CPS2RECOMP_N64
DEFINE_RSP_UCODE(rsp_tiles); // (port_n64/rsp_tiles.S)
extern "C" void __rdpq_autosync_use(uint32_t res); // (libdragon rdpq.c: marca recursos do RDP como em uso)
#endif

namespace cps2recomp {

namespace {
    // Registradores (video/video.cpp)
    enum { kScroll1Base = 1, kOtherBase = 4, kScroll1X = 6, kRowScrollOffset = 16, kVideoControl = 17 };
    enum { kObjXOffset = 4, kObjYOffset = 5 };
    constexpr int kW = 384, kH = 224, kTop = (240 - kH) / 2;
    constexpr int kFirstColumn = 64, kFirstLine = 16;

    inline uint16_t W16(const uint8_t *p) {
        return static_cast<uint16_t>((p[0] << 8) | p[1]);
    }

    // --- Cache de tiles na RDRAM: o RDP nao le o cartucho; os tiles vem por DMA ---
    struct Pool {
        int bytes = 0, count = 0, mask = 0, shift=0;
        unsigned cursor=0,tombstones=0;
        uint8_t *data = nullptr;
        uint32_t *tag = nullptr;  // (endereco nos graficos + 1; 0: vazio)
        uint32_t *used = nullptr; // (o frame em que foi usado por ultimo)
        uint16_t *opacity=nullptr; // 16 rows of opacity bits a slot (16x16 tiles), made when first asked for
        uint8_t *opacityValid=nullptr;
        // Tabela de busca (enderecamento aberto): cada entrada tem o tile e o lugar dele juntos, entao achar um tile e quase
        // sempre uma leitura. 0: vazia; kGone: apagada.
        uint32_t *lookup=nullptr;
        static constexpr uint32_t kGone = 1;
        static constexpr unsigned kSlotBits = 12;
        uint32_t KeyOf(uint32_t at) const { return ((at >> shift) + 1) << kSlotBits; }
        unsigned Bucket(uint32_t at) const { return ((at >> shift) * 2654435761u) >> bucketShift; }
        int bucketShift = 0;
        void Put(uint32_t at,unsigned slot){
            unsigned b=Bucket(at);
            while(lookup[b]>kGone)b=(b+1)&mask;
            if(lookup[b]==kGone)tombstones--;
            lookup[b]=KeyOf(at)|slot;
        }
        void Erase(unsigned slot){
            const uint32_t at=tag[slot]-1,want=KeyOf(at)|slot;
            unsigned b=Bucket(at);
            while(lookup[b]!=want){assertf(lookup[b],"tile fora da tabela");b=(b+1)&mask;}
            lookup[b]=kGone;tombstones++;
        }
        void Rehash(){
            memset(lookup,0,(mask+1)*sizeof(uint32_t));tombstones=0;
            for(int i=0;i<count;i++)if(tag[i])Put(tag[i]-1,i);
        }
        void Init(int b, int n) {
            bytes = b;
            shift=b==64?6:b==128?7:9;
            count = n; // (qualquer tamanho; a tabela de busca e a potencia de 2 acima do dobro)
            unsigned buckets = 1; bucketShift = 32; while (buckets < unsigned(n) * 4) { buckets <<= 1; bucketShift--; }
            mask = int(buckets - 1);
            data = static_cast<uint8_t *>(memalign(16, static_cast<size_t>(b) * n));
            tag = new uint32_t[n]();
            used = new uint32_t[n]();
            lookup = new uint32_t[buckets]();
            if (b == 128) {
                opacity = new uint16_t[n * 16];
                opacityValid = new uint8_t[n]();
            }
        }
    };
    // (no bloco de posicoes fixas do cache de dados: runtime/cart_n64.h)
    static_assert(kHotPools + 3 * ((sizeof(Pool) + 15) & ~size_t(15)) <= kHotRender, "os depositos nao cabem no bloco");
    Pool &g_pool8 = *new (HotArena() + kHotPools) Pool();
    Pool &g_pool16 = *new (HotArena() + kHotPools + ((sizeof(Pool) + 15) & ~size_t(15))) Pool();
    Pool &g_pool32 = *new (HotArena() + kHotPools + 2 * ((sizeof(Pool) + 15) & ~size_t(15))) Pool();
    Pool g_poolMap; // (tiles 16x16 dos cenarios: separados dos sprites, que os expulsavam justo quando o cenario muda de cor)
    // As variaveis que o desenho le a cada tile (Scroll, Fetch, BlitList) tambem no bloco de posicoes fixas do cache de
    // dados, numa faixa propria: soltas, a posicao delas mudava de um build para outro e ja fez o BlitList ter 5 vezes
    // mais recargas por colidir com outra coisa quente (medido no ares-64)
    struct RenderHot {
        uint32_t gfxPi = 0;            // endereco PI dos graficos no cartucho
        size_t gfxSize = 0;
        const uint8_t *empty = nullptr; // 1 bit por meio bloco de 64 bytes
        uint32_t frame = 1, frameStart = 1, doneSeg = 0;
        unsigned fetchSinceCheckpoint = 0;
        int checkpointCount = 0;
        Stats *stats = nullptr;
        surface_t *target = nullptr;
        int top = kTop;
        bool bitsOnly = false, rspTiles = true;
        int bandFrom = 0, bandTo = kH;
        unsigned priorityMark = 0;
        uint16_t *tlut = nullptr;
        uint32_t tilesOvl = 0;
        uint32_t *list = nullptr;
        unsigned listUsed = 0, listStart = 0;
    };
    static_assert(kHotRender + sizeof(RenderHot) <= kHotArenaBytes, "as variaveis do desenho nao cabem no bloco");
    RenderHot &g_rh = *new (HotArena() + kHotRender) RenderHot();
#define g_gfxPi (g_rh.gfxPi)
#define g_gfxSize (g_rh.gfxSize)
#define g_empty (g_rh.empty)
#define g_frame (g_rh.frame)
#define g_frameStart (g_rh.frameStart)
#define g_doneSeg (g_rh.doneSeg)
#define g_fetchSinceCheckpoint (g_rh.fetchSinceCheckpoint)
#define g_checkpointCount (g_rh.checkpointCount)
#define g_stats (g_rh.stats)
#define g_target (g_rh.target)
#define g_top (g_rh.top)
#define g_bitsOnly (g_rh.bitsOnly)
#define g_rspTiles (g_rh.rspTiles)
#define g_bandFrom (g_rh.bandFrom)
#define g_bandTo (g_rh.bandTo)
#define g_priorityMark (g_rh.priorityMark)
    // Faixa de linhas da tela (0..kH) em que o desenho na tela esta sendo feito: a tela inteira, ou uma das faixas do
    // caminho com Z-buffer (cada faixa tem o seu Z-buffer de 56 linhas). Os cortes (scissor) na tela usam esta faixa.
    // Espelhado: o primeiro pixel le o texel w - 1 (o retangulo do RDP le S, S - 1, ...). Antes comecava em w, fora do
    // tile: o RDP prendia no ultimo texel, a primeira coluna (ou linha) saia repetida e a ultima sumia, e a posse pixel a
    // pixel da CPU, que conta o espelho certo, ficava 1 pixel fora do que o RDP desenhava. -DDDSOM_OLD_FLIP: como antes.
#ifdef DDSOM_OLD_FLIP
    constexpr int kFlipTexel = 0;
#else
    constexpr int kFlipTexel = 1;
#endif
    int g_clipFrom = 0, g_clipTo = 0;
    inline bool ClipFull() { return g_clipFrom == 0 && g_clipTo == 0; }
    inline int ClipY0() { return ClipFull() ? 0 : g_clipFrom; }
    inline int ClipY1() { return ClipFull() ? kH : g_clipTo; }
#define g_tlut (g_rh.tlut)
#define g_tilesOvl (g_rh.tilesOvl)
#define g_list (g_rh.list)
#define g_listUsed (g_rh.listUsed)
#define g_listStart (g_rh.listStart)
    inline uint8_t EmptyByte(unsigned at) { return g_empty[at]; }
    // Reuso dos tiles dos depositos sem parar a CPU: um tile marcado com um trecho (g_frame) ja lido pelo RDP pode
    // ser trocado. Quando um deposito ja usou 1/4 dos lugares no quadro, um "checkpoint" vai na fila sem esperar
    // (rdpq_fence + syncpoint: passa quando o RDP terminou tudo o que veio antes); quando o deposito lota, os tiles
    // dos trechos de checkpoints ja passados sao reaproveitados, e so se nenhum passou a CPU espera o mais antigo.
    // Antes: rdpq_detach_wait (o quadro inteiro ate ali) e um novo attach, a cada vez que um deposito lotava.
#ifdef CPS2RECOMP_N64
    struct Checkpoint { rspq_syncpoint_t sp; uint32_t seg; };
    Checkpoint g_checkpoints[8];
#endif
    uint32_t g_planePalVersion[3] = {}; // (muda quando alguma cor do cenario muda)
    uint16_t g_groupVersion[0xC0] = {};  // (muda quando alguma cor do grupo de 16 muda)
    // Mascaras por pixel do desenho, intercaladas: para cada grupo de 32 pixels de uma linha, a posse (c) e os 3 bits de
    // prioridade (p0, p1, p2) ficam juntos numa linha de 16 bytes do cache de dados. Antes eram 4 matrizes separadas e
    // cada linha de 16 pixels de um sprite custava 4 recargas do cache (8 KB) em vez de 1 (cena do fogo: ~80 KB lidos por quadro).
    struct MaskCell { uint32_t c, p[3]; };
    alignas(64) MaskCell g_mask[kH][kW/32]; // (64: tambem serve de Z-buffer, e o RDP exige)
    constexpr unsigned kMaskStride = sizeof(MaskCell) / sizeof(uint32_t); // (palavras entre dois grupos de 32 pixels)
    inline uint32_t *ClaimRow(int y) { return &g_mask[y][0].c; }
    inline uint32_t *PriorityRow(unsigned k, int y) { return &g_mask[y][0].p[k]; }
    uint32_t g_rowGen[kH], g_rowGenNow = 0; // linha y de g_mask ja zerada neste quadro quando g_rowGen[y]==g_rowGenNow
    uint8_t g_spriteCells[(kW/8)*(kH/8)];
    // Plano guardado em cache e sprites de prioridade irregular: a imagem sai do cache, e uma segunda passada so calcula os
    // bits de opacidade do plano (g_priority), e so nos tiles que encostam em celulas de sprite (sem comandos de desenho)
    bool SpriteCovered(int x, int y, int w, int h) {
        int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > kW ? kW : x + w, y1 = y + h > kH ? kH : y + h;
        for (int gy = y0 / 8; gy < (y1 + 7) / 8; gy++)
            for (int gx = x0 / 8; gx < (x1 + 7) / 8; gx++)
                if (g_spriteCells[gy * (kW / 8) + gx]) return true;
        return false;
    }
    constexpr unsigned kResolvedSlots = 128;
    alignas(16) uint8_t g_resolved[kResolvedSlots][128];
    void FlushCaches();
    // Eight CI4 pens -> eight opacity bits. Bit zero is the leftmost screen pixel.
    unsigned Opaque8(const uint8_t*p,bool flip){
#if defined(CPS2RECOMP_N64) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        typedef uint32_t WordAlias __attribute__((may_alias, aligned(1)));
        uint32_t v = ~(*reinterpret_cast<const WordAlias*>(p));
#else
        uint32_t v=~(uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]);
#endif
        v=(v|(v>>1)|(v>>2)|(v>>3))&0x11111111u;
        v=(v|(v>>3))&0x03030303u;v=(v|(v>>6))&0x000f000fu;v=(v|(v>>12))&255;
        if(!flip){v=((v>>1)&0x55)|((v&0x55)<<1);v=((v>>2)&0x33)|((v&0x33)<<2);v=(v>>4)|(v<<4);}
        return v&255;
    }
    constexpr auto ReverseBytes(){
        std::array<uint8_t,256> t{};
        for(unsigned i=0;i<256;i++){unsigned r=0;for(unsigned b=0;b<8;b++)if(i&(1u<<b))r|=1u<<(7-b);t[i]=uint8_t(r);}
        return t;
    }
    constexpr auto g_reverse8=ReverseBytes();
    unsigned Reverse16(unsigned v){return unsigned(g_reverse8[v&255])<<8|g_reverse8[(v>>8)&255];}
    // The opacity bits of a 16x16 tile's 16 rows as the tile is stored (not flipped), kept with the tile in its pool
    const uint16_t*Opacity16(Pool&pool,const uint8_t*tex){
        const unsigned slot=unsigned((tex-pool.data)/pool.bytes);
        uint16_t*rows=pool.opacity+slot*16;
        if(!pool.opacityValid[slot]){
            for(unsigned dy=0;dy<16;dy++)rows[dy]=uint16_t(Opaque8(tex+dy*8,false)|(Opaque8(tex+dy*8+4,false)<<8));
            pool.opacityValid[slot]=1;
        }
        return rows;
    }
    // (row: ClaimRow/PriorityRow, passo kMaskStride entre os grupos de 32 pixels)
    unsigned RowBits(const uint32_t*row,unsigned x){
        unsigned shift=x&31,bits=row[x/32*kMaskStride]>>shift;
        if(shift&&x/32+1<kW/32)bits|=row[(x/32+1)*kMaskStride]<<(32-shift);
        return bits;
    }
    void Claim(uint32_t*row,unsigned x,unsigned bits){
        unsigned shift=x&31;row[x/32*kMaskStride]|=bits<<shift;
        if(shift&&x/32+1<kW/32)row[(x/32+1)*kMaskStride]|=bits>>(32-shift);
    }
    template <bool crossesWord>
    inline unsigned ClaimAndGetHidden(uint32_t *row, unsigned shift, unsigned opacity) {
        const uint32_t first = row[0];
        row[0] = first | (opacity << shift);
        unsigned occupied = first >> shift;
        if constexpr (crossesWord) {
            const unsigned remaining = 32 - shift;
            const uint32_t second = row[1];
            row[1] = second | (opacity >> remaining);
            occupied |= second << remaining;
        }
        return opacity & occupied;
    }
    unsigned BackgroundHidden(unsigned mask, unsigned a, unsigned b, unsigned c) {
        switch (mask) {
        case 0x00: return 0;
        case 0x02: return a & ~b & ~c;
        case 0x0C: return b & ~c;
        case 0x0E: return (a | b) & ~c;
        case 0xF0: return c;
        case 0xF2: return c | (a & ~b);
        case 0xFC: return b | c;
        case 0xFE: return a | b | c;
        case 0xFF: return ~0u;
        default:
            unsigned hidden = 0;
            for (unsigned p = 0; p < 8; ++p) {
                if (mask & (1u << p))
                    hidden |= (p & 1 ? a : ~a) & (p & 2 ? b : ~b) & (p & 4 ? c : ~c);
            }
            return hidden;
        }
    }
    constexpr auto PenMasks(){
        std::array<uint32_t,256> result{};
        for(unsigned bits=0;bits<256;bits++)for(unsigned x=0;x<8;x++)if(bits&(1u<<x))result[bits]|=15u<<((7-x)*4);
        return result;
    }
    constexpr auto g_penMasks=PenMasks();
    void ResolvedRow(uint8_t*out,const uint8_t*src,unsigned visible,bool flip){
        for(unsigned half=0;half<2;half++){
            auto*p=src+(flip?1-half:half)*4;
            uint32_t v;
            if(flip){
                v=uint32_t(p[3])<<24|uint32_t(p[2])<<16|uint32_t(p[1])<<8|p[0];
                v=((v>>4)&0x0f0f0f0f)|((v&0x0f0f0f0f)<<4);
            }else{
#if defined(CPS2RECOMP_N64) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
                typedef uint32_t Word32 __attribute__((may_alias, aligned(4)));
                v=*reinterpret_cast<const Word32*>(p);
#else
                v=uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];
#endif
            }
            v|=~g_penMasks[(visible>>(half*8))&255];
#if defined(CPS2RECOMP_N64) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
            typedef uint32_t Word32 __attribute__((may_alias, aligned(4)));
            *reinterpret_cast<Word32*>(out+half*4)=v;
#else
            out[half*4]=v>>24;out[half*4+1]=v>>16;out[half*4+2]=v>>8;out[half*4+3]=v;
#endif
        }
    }

    // Paletas: as 0xC00 cores em RGBA5551, a pen 15 de cada grupo transparente
    int g_tlutGroup[16];
    bool g_tlutMap = true, g_tmemCache = true; // (teste: L e R alternam)
    bool g_hideSprites = false, g_hidePlanes = false; // (painel de medicao no console)
    uint32_t g_tlutUsed[16];
    uint32_t g_tlutTick = 0;

    __attribute__((always_inline)) inline bool Empty(uint32_t at, int bytes, int half) {
        // Each size is aligned to its own size in the cartridge graphics.
        const unsigned byte = at >> 8;
        const unsigned flags = EmptyByte(byte);
        const unsigned shift = (at >> 5) & 7;
        if (bytes == 64) return (flags >> (shift + half)) & 1;
        if (bytes == 128) return ((flags >> shift) & 15) == 15;
        return flags == 0xFF && EmptyByte(byte + 1) == 0xFF;
    }

    void ListFlush();
    void CheckpointTiles() {
        g_fetchSinceCheckpoint = 0;
#ifdef CPS2RECOMP_N64
        if (g_checkpointCount == int(sizeof g_checkpoints / sizeof g_checkpoints[0])) return;
        ListFlush(); // (os tiles da lista ate aqui entram no trecho que este checkpoint fecha)
        rdpq_fence();
        g_checkpoints[g_checkpointCount++] = {rspq_syncpoint_new(), g_frame};
        rspq_flush();
        g_frame++;
#endif
    }
    // Os trechos ja lidos pelo RDP; com wait, espera o mais antigo se nenhum passou. Devolve se algum passou.
    bool ReclaimTiles(bool wait) {
#ifdef CPS2RECOMP_N64
        bool any = false;
        while (g_checkpointCount && (rspq_syncpoint_check(g_checkpoints[0].sp) || (wait && !any))) {
            if (wait && !any) rspq_syncpoint_wait(g_checkpoints[0].sp);
            g_doneSeg = g_checkpoints[0].seg;
            for (int i = 1; i < g_checkpointCount; i++) g_checkpoints[i - 1] = g_checkpoints[i];
            --g_checkpointCount;
            any = true;
        }
        return any;
#else
        return false;
#endif
    }
    __attribute__((noinline)) void TileDma(void *dst, uint32_t pi, uint32_t n) { dma_read(dst, pi, n); }
    // (Later: a leitura do cartucho fica na fila do PI e a CPU segue; WaitTiles antes de alguem ler os tiles)
    bool g_readsPending = false;
    inline void WaitTiles() { if (g_readsPending) { g_readsPending = false; dma_wait(); } }
    const uint8_t *FetchMiss(Pool &pool, uint32_t at, bool later);
    template <bool Later = false> inline const uint8_t *Fetch(Pool &pool, uint32_t at) {
        const uint32_t key = pool.KeyOf(at);
        for (unsigned b = pool.Bucket(at);; b = (b + 1) & pool.mask) {
            const uint32_t entry = pool.lookup[b];
            if (__builtin_expect((entry ^ key) < (1u << Pool::kSlotBits), 1)) {
                const unsigned s = entry & ((1u << Pool::kSlotBits) - 1);
                pool.used[s] = g_frame;
                return pool.data + (size_t(s) << pool.shift);
            }
            if (!entry) return FetchMiss(pool, at, Later);
        }
    }
    __attribute__((noinline)) const uint8_t *FetchMiss(Pool &pool, uint32_t at, bool later) {
        if (++g_fetchSinceCheckpoint >= 96) CheckpointTiles(); // (antes de o menor deposito, de 128, lotar)
        for (int probe = 0; probe < pool.count; probe++) {
            unsigned s = pool.cursor + unsigned(probe); if (s >= unsigned(pool.count)) s -= unsigned(pool.count);
            if (pool.used[s] < g_frameStart || pool.used[s] <= g_doneSeg) {
                pool.cursor = s + 1 == unsigned(pool.count) ? 0 : s + 1;
                uint8_t *dst = pool.data + static_cast<size_t>(s) * pool.bytes;
                const uint32_t t0 = get_ticks_us();
                data_cache_hit_invalidate(dst, pool.bytes);
                if (later) { dma_read_async(dst, g_gfxPi + at, pool.bytes); g_readsPending = true; }
                else TileDma(dst, g_gfxPi + at, pool.bytes);
                g_stats->uploadUs += get_ticks_us() - t0;
                g_stats->misses++;
                if (pool.opacityValid) pool.opacityValid[s] = 0;
                if(pool.tag[s])pool.Erase(s);
                pool.tag[s] = at + 1;
                pool.used[s] = g_frame;
                if(pool.tombstones>unsigned(pool.count/2))pool.Rehash();else pool.Put(at,s);
                return dst;
            }
        }
        g_stats->overflow++; // Capacity pressure: complete pending reads and recycle, never drop a tile.
        if (!ReclaimTiles(false)) {
            const uint32_t start = get_ticks_us();
            if (!ReclaimTiles(true)) { CheckpointTiles(); ReclaimTiles(true); }
            g_stats->cacheWaitUs += get_ticks_us() - start;
            ++g_stats->cacheWaits;
        }
        return later ? Fetch<true>(pool, at) : Fetch(pool, at);
    }

    // O mesmo tile de novo no quadro: se a posicao guardada ainda e dele, so a marca como usada (sem a busca do Fetch)
    inline const uint8_t *Refetch(Pool &pool, uint32_t at, const uint8_t *tex) {
        if (tex) {
            const unsigned s = unsigned((tex - pool.data) / pool.bytes);
            if (pool.tag[s] == at + 1) { pool.used[s] = g_frame; return tex; }
        }
        return Fetch(pool, at);
    }

    // Paletas na TMEM: 16 posicoes; grupo -> posicao por tabela direta (sem busca a cada retangulo)
    int g_groupSlot[0xC0];
    int TlutSlot(int group) {
        g_tlutTick++;
        if (!g_tlutMap) { // (busca nos 16 slots, como antes)
            int best = 0;
            for (int k = 0; k < 16; k++) {
                if (g_tlutGroup[k] == group) { g_tlutUsed[k] = g_tlutTick; return k; }
                if (g_tlutUsed[k] < g_tlutUsed[best]) best = k;
            }
            rdpq_tex_upload_tlut(&g_tlut[group * 16], best * 16, 16);
            g_tlutGroup[best] = group;
            g_tlutUsed[best] = g_tlutTick;
            g_stats->tlutLoads++;
            return best;
        }
        int s = g_groupSlot[group];
        if (s >= 0) {
            g_tlutUsed[s] = g_tlutTick;
            return s;
        }
        s = 0;
        for (int k = 1; k < 16; k++) {
            if (g_tlutUsed[k] < g_tlutUsed[s]) s = k;
        }
        if (g_tlutGroup[s] >= 0) g_groupSlot[g_tlutGroup[s]] = -1;
        rdpq_tex_upload_tlut(&g_tlut[group * 16], s * 16, 16);
        g_tlutGroup[s] = group;
        g_groupSlot[group] = s;
        g_tlutUsed[s] = g_tlutTick;
        g_stats->tlutLoads++;
        return s;
    }

    // Um tile: textura de tw x th (CI4, linhas de stride bytes), a parte s0..s0+w, t0..t0+h desenhada em x, y.
    // Os tiles ficam guardados na TMEM: 12 posicoes de 128 bytes (tiles 8x8 e 16x16) e uma de 512 (32x32), na metade
    // de baixo (a de cima e das paletas). Um tile que ja esta la so troca o descritor; senao, entra por LOAD_BLOCK
    // (o bloco CI4 como texels de 16 bits) no lugar do usado ha mais tempo.
    constexpr int kTmemSlots = 12;
    const uint8_t *g_tmemTex[kTmemSlots + 1];
    uint32_t g_tmemUsed[kTmemSlots + 1];
    uint32_t g_tmemTick = 0;
    uint8_t g_tmemHead[256], g_tmemNext[kTmemSlots];
    inline unsigned TmemHashOf(const uint8_t *t) { return (static_cast<unsigned>(reinterpret_cast<uintptr_t>(t)) >> 6) & 255u; }
    void TmemUnlink(int slot) { // remove the tile that occupies the slot from its hash chain
        const uint8_t *old = g_tmemTex[slot];
        if (!old) return;
        uint8_t *link = &g_tmemHead[TmemHashOf(old)];
        while (*link) {
            if (*link == slot + 1) { *link = g_tmemNext[slot]; break; }
            link = &g_tmemNext[*link - 1];
        }
        g_tmemTex[slot] = nullptr;
    }
    int g_lastSlot = -1, g_lastPalette = -1;
    int g_lastWidth = 0, g_lastHeight = 0, g_lastStride = 0;

    void ResetGpuState(){
        rdpq_set_mode_standard();rdpq_mode_tlut(TLUT_RGBA16);rdpq_mode_alphacompare(1);rdpq_mode_filter(FILTER_POINT);
        if (g_top == kTop && !ClipFull()) rdpq_set_scissor(0, g_top + g_clipFrom, kW, g_top + g_clipTo);
        else rdpq_set_scissor(0,g_top,kW,g_top+kH);
        for(int s=0;s<16;s++){g_tlutGroup[s]=-1;g_tlutUsed[s]=0;}
        for(int k=0;k<=kTmemSlots;k++){g_tmemTex[k]=nullptr;g_tmemUsed[k]=0;}
        for(int k=0;k<256;k++)g_tmemHead[k]=0;
        for(int g=0;g<0xc0;g++)g_groupSlot[g]=-1;
        g_lastSlot=g_lastPalette=-1;
        g_lastWidth=g_lastHeight=g_lastStride=0;
    }
    void ListFlush();
    void FlushCaches(){
        assertf(g_target, "Missing render target");
        ListFlush(); // (os tiles da lista leem posicoes dos depositos: vao antes de esperar o RDP e reciclar)
        const uint32_t start = get_ticks_us();
        rdpq_detach_wait();
        g_stats->cacheWaitUs += get_ticks_us() - start;
        ++g_stats->cacheWaits;
        rdpq_attach(g_target, nullptr);
        g_frame++;ResetGpuState();
#ifdef CPS2RECOMP_N64
        g_checkpointCount = 0; // (o RDP terminou tudo: todos os trechos ate aqui estao livres)
#endif
        g_doneSeg = g_frame - 1;
    }
    // A parte de CPU do Blit que nao gera comandos: as mascaras de prioridade dos cenarios (so com g_priorityMark)
    void PriorityBits(const uint8_t *tex, int stride, int x, int y, int w, int h, int s0, int t0, bool flipX, bool flipY);
    void BlitCommands(const uint8_t *tex, int tw, int th, int stride, int group, int x, int y, int w, int h, int s0, int t0,
                      bool flipX, bool flipY);
    void Blit(const uint8_t *tex, int tw, int th, int stride, int group, int x, int y, int w, int h, int s0, int t0,
              bool flipX, bool flipY) {
#ifdef CPS2RECOMP_N64
        static unsigned service=0;if((++service&31)==0)ddsom::AudioPoll();
#endif
        PriorityBits(tex, stride, x, y, w, h, s0, t0, flipX, flipY);
        if (g_bitsOnly) return;
        BlitCommands(tex, tw, th, stride, group, x, y, w, h, s0, t0, flipX, flipY);
    }
    void PriorityBits(const uint8_t *tex, int stride, int x, int y, int w, int h, int s0, int t0, bool flipX, bool flipY) {
        if(g_priorityMark){
            int x0=x<0?0:x,y0=y<0?0:y,x1=x+w>kW?kW:x+w,y1=y+h>kH?kH:y+h;
            bool covered=false;
            for(int gy=y0/8;gy<(y1+7)/8&&!covered;gy++)for(int gx=x0/8;gx<(x1+7)/8;gx++)if(g_spriteCells[gy*(kW/8)+gx]){covered=true;break;}
            unsigned layer=g_priorityMark==1?0:g_priorityMark==2?1:2;
            if(covered)for(int py=y0;py<y1;py++)for(int chunk=0;chunk<w;chunk+=8){
                int px=x+chunk;if(px+8<=0||px>=kW)continue;
                int left=px<0?0:px,right=px+8>kW?kW:px+8;
                if(!g_spriteCells[(py/8)*(kW/8)+left/8]&&!g_spriteCells[(py/8)*(kW/8)+(right-1)/8])continue;
                int sx=s0+(flipX?w-8-chunk:chunk),sy=t0+(flipY?h-1-(py-y):py-y);
                unsigned bits=Opaque8(tex+sy*stride+sx/2,flipX);
                if(px<0){bits>>=-px;px=0;}
                bits&=(1u<<(right-px))-1;
                auto*row=PriorityRow(layer,py);unsigned shift=px&31;
                row[px/32*kMaskStride]|=bits<<shift;
                if(shift>24&&px/32+1<kW/32)row[(px/32+1)*kMaskStride]|=bits>>(32-shift);
            }
        }
    }
    void BlitCommands(const uint8_t *tex, int tw, int th, int stride, int group, int x, int y, int w, int h, int s0, int t0,
                      bool flipX, bool flipY) {
        const int palette = TlutSlot(group);
        g_tmemTick++;
        int slot;
        if (!g_tmemCache) {
            slot = 0; // (uma posicao so: recarrega sempre que o tile muda, como antes)
        } else if (tw == 32) {
            slot = kTmemSlots; // (a posicao de 512 bytes)
        } else {
            const unsigned h8 = TmemHashOf(tex);
            slot = -1;
            if (g_lastSlot >= 0 && g_lastSlot < kTmemSlots && g_tmemTex[g_lastSlot] == tex) {
                slot = g_lastSlot; // (the tile of the last rectangle again: no search)
            } else {
                for (unsigned e = g_tmemHead[h8]; e; e = g_tmemNext[e - 1]) {
                    if (g_tmemTex[e - 1] == tex) { slot = static_cast<int>(e) - 1; break; }
                }
            }
            if (slot < 0) { // real miss: the least recently used slot is evicted
                slot = 0;
                for (int k = 1; k < kTmemSlots; k++) if (g_tmemUsed[k] < g_tmemUsed[slot]) slot = k;
                TmemUnlink(slot);
            }
        }
        const int tmem = slot * 128;
        if (g_tmemTex[slot] != tex) {
            if (slot < kTmemSlots) TmemUnlink(slot);
            const int bytes = stride * th;
            rdpq_set_texture_image_raw(0, PhysicalAddr(tex), FMT_RGBA16, bytes / 2, 1);
            rdpq_set_tile(TILE1, FMT_RGBA16, tmem, 0, NULL);
            rdpq_load_block(TILE1, 0, 0, bytes / 2, stride);
            g_tmemTex[slot] = tex;
            if (slot < kTmemSlots) {
                uint8_t &head = g_tmemHead[TmemHashOf(tex)];
                g_tmemNext[slot] = head;
                head = static_cast<uint8_t>(slot + 1);
            }
            g_stats->uploads++;
        }
        g_tmemUsed[slot] = g_tmemTick;
        if (slot != g_lastSlot || palette != g_lastPalette || stride != g_lastStride) {
            rdpq_tileparms_t parms = {};
            parms.palette = static_cast<uint8_t>(palette);
            rdpq_set_tile(TILE0, FMT_CI4, tmem, stride, &parms);
            g_lastSlot = slot;
            g_lastPalette = palette;
            g_lastStride = stride;
            g_stats->descriptors++;
        }
        if (tw != g_lastWidth || th != g_lastHeight) {
            rdpq_set_tile_size(TILE0, 0, 0, tw, th);
            g_lastWidth = tw;
            g_lastHeight = th;
        }
        // Mesmo resultado de rdpq_texture_rectangle_scaled: os incrementos sao sempre +-1.0 (tile 1:1), sem divisoes nem float.
        // (verificado contra a versao do libdragon em 5 milhoes de casos: palavras de comando identicas)
        int32_t X0 = x * 4, Y0 = (y + g_top) * 4, X1 = (x + w) * 4, Y1 = (y + g_top + h) * 4;
        int32_t S = (flipX ? s0 + w - kFlipTexel : s0) * 32, T = (flipY ? t0 + h - kFlipTexel : t0) * 32;
        const int32_t dsdx = flipX ? -1024 : 1024, dtdy = flipY ? -1024 : 1024;
        if (w > 0 && h > 0) {
            if (X0 < 0) { S -= X0 * (dsdx >> 7); X0 = 0; }
            if (Y0 < 0) { T -= Y0 * (dtdy >> 7); Y0 = 0; }
            if (X0 < X1 && Y0 < Y1) {
                if (X1 > 4095 || Y1 > 4095) {
                    rdpq_texture_rectangle_scaled(TILE0, x, y + g_top, x + w, y + g_top + h, flipX ? s0 + w : s0, flipY ? t0 + h : t0, flipX ? s0 : s0 + w, flipY ? t0 : t0 + h);
                } else {
                    __rdpq_texture_rectangle_raw_fx(TILE0, X0, Y0, X1, Y1, S, T, dsdx, dtdy);
                }
            }
        }
        g_stats->rects++;
    }

    // --- Tiles desenhados pelo RSP (rsp_tiles.S) ---
    // A CPU so escreve 16 bytes por tile numa lista; o microcodigo escolhe as posicoes de paleta e de textura na TMEM e
    // gera os comandos que BlitCommands gerava (mesmas escolhas, mesmas sincronizacoes). A lista de um quadro so e
    // reaproveitada no quadro seguinte, quando o RDP (e portanto o RSP) ja terminou o anterior (main.cpp).
    constexpr unsigned kListCap = 4096;
    void ForgetTmem() { // a CPU nao sabe mais o que ha na TMEM nem nas paletas
        for (int s = 0; s < 16; s++) { g_tlutGroup[s] = -1; g_tlutUsed[s] = 0; }
        for (int k = 0; k <= kTmemSlots; k++) { g_tmemTex[k] = nullptr; g_tmemUsed[k] = 0; }
        for (int k = 0; k < 256; k++) g_tmemHead[k] = 0;
        for (int g = 0; g < 0xC0; g++) g_groupSlot[g] = -1;
        g_lastSlot = g_lastPalette = -1;
        g_lastWidth = g_lastHeight = g_lastStride = 0;
    }
    void ListFlush() {
        if (g_listUsed == g_listStart) return;
        WaitTiles();
#ifdef CPS2RECOMP_N64
        uint32_t *first = g_list + g_listStart * 4;
        const unsigned n = g_listUsed - g_listStart;
        data_cache_hit_writeback(first, n * 16);
        rspq_write(g_tilesOvl, 0, n, PhysicalAddr(first), PhysicalAddr(g_tlut));
        // os comandos do RSP usaram tiles, TMEM e o pipe: os proximos do rdpq sincronizam como se fossem dele
        __rdpq_autosync_use(AUTOSYNC_PIPE | AUTOSYNC_TILES | AUTOSYNC_TMEMS);
#endif
        g_listStart = g_listUsed;
        ForgetTmem();
    }
    void BlitList(const uint8_t *tex, int tw, int th, int stride, int group, int x, int y, int w, int h, int s0, int t0,
                  bool flipX, bool flipY) {
#ifdef CPS2RECOMP_N64
        static unsigned service=0;if((++service&31)==0)ddsom::AudioPoll();
#endif
        if (g_priorityMark) PriorityBits(tex, stride, x, y, w, h, s0, t0, flipX, flipY);
        const int code =(tw == 16 && th == 8 && stride == 8) ? 0 : (tw == 16 && th == 16 && stride == 8) ? 1
                       : (tw == 32 && th == 32 && stride == 16) ? 2 : -1;
        int32_t X0 = x * 4, Y0 = (y + g_top) * 4, X1 = (x + w) * 4, Y1 = (y + g_top + h) * 4;
        int32_t S = (flipX ? s0 + w - kFlipTexel : s0) * 32, T = (flipY ? t0 + h - kFlipTexel : t0) * 32;
        const int32_t dsdx = flipX ? -1024 : 1024, dtdy = flipY ? -1024 : 1024;
        if (w > 0 && h > 0) {
            if (X0 < 0) { S -= X0 * (dsdx >> 7); X0 = 0; }
            if (Y0 < 0) { T -= Y0 * (dtdy >> 7); Y0 = 0; }
        }
        if (!g_rspTiles || !g_list || code < 0 || g_listUsed >= kListCap || X1 > 4095 || Y1 > 4095 ||
            group < 0 || group >= 0xC0) {
            ListFlush(); // (a ordem dos comandos se mantem: o que ja esta na lista vai antes)
            BlitCommands(tex, tw, th, stride, group, x, y, w, h, s0, t0, flipX, flipY);
            return;
        }
        g_stats->rects++;
        if (!(w > 0 && h > 0 && X0 < X1 && Y0 < Y1)) return; // (nada a desenhar)
#ifdef CPS2RECOMP_N64
        uint32_t *e = g_list + g_listUsed * 4;
        e[0] = uint32_t(group) << 24 | uint32_t(X1 & 0xFFF) << 12 | uint32_t(Y1 & 0xFFF);
        e[1] = uint32_t(code) << 30 | (flipY ? 1u << 25 : 0) | (flipX ? 1u << 24 : 0) | uint32_t(X0 & 0xFFF) << 12 | uint32_t(Y0 & 0xFFF);
        e[2] = uint32_t(S & 0xFFFF) << 16 | uint32_t(T & 0xFFFF);
        e[3] = PhysicalAddr(tex);
        g_listUsed++;
#endif
    }
    // Reenvia ao RSP um trecho da lista ja escrito (e com writeback): a mesma lista serve as duas passadas do Z-buffer
    void ListSend(unsigned first, unsigned n) {
#ifdef CPS2RECOMP_N64
        if (!n) return;
        rspq_write(g_tilesOvl, 0, n, PhysicalAddr(g_list + first * 4), PhysicalAddr(g_tlut));
        __rdpq_autosync_use(AUTOSYNC_PIPE | AUTOSYNC_TILES | AUTOSYNC_TMEMS);
#endif
        ForgetTmem();
    }
    // Profundidade fixa (SET_PRIM_DEPTH) dos proximos retangulos, na ordem da lista (entrada de tamanho 3 no microcodigo)
    void ListDepth(uint16_t z) {
#ifdef CPS2RECOMP_N64
        if (!g_rspTiles || !g_list || g_listUsed >= kListCap) { ListFlush(); rdpq_set_prim_depth_raw(z, 0); return; }
        uint32_t *e = g_list + g_listUsed * 4;
        e[0] = 0; e[1] = 3u << 30; e[2] = uint32_t(z) << 16; e[3] = 0;
        g_listUsed++;
#else
        (void)z;
#endif
    }
} // namespace

struct N64Video {
    static void Scroll(NativeBoard &v, int which) {
        struct BackgroundTiming {
            const uint32_t start = get_ticks_us();
            ~BackgroundTiming() { g_stats->backgroundUs += get_ticks_us() - start; }
        } timing;
        const uint16_t *a = v.cpsA;
        const uint8_t *vram = v.videoRam;
        const uint32_t base = (static_cast<uint32_t>(a[kScroll1Base + which]) * 256) & ~0x3FFFu & 0x3FFFF;
        const uint8_t *map = &vram[base];
        const int shift = 3 + which, size = 1 << shift;
        const uint32_t mapMask = (64u << shift) - 1;
        const uint32_t scrollY = a[kScroll1X + which * 2 + 1];
        const bool rowScroll = which == 1 && (a[kVideoControl] & 1);
        const uint32_t other = (static_cast<uint32_t>(a[kOtherBase]) * 256) & ~0x7FFu & 0x3FFFF;
        auto lineX = [&](int ly) -> uint32_t {
            uint32_t x = a[kScroll1X + which * 2];
            if (rowScroll) {
                x += W16(&vram[other + (((ly + kFirstLine + a[kRowScrollOffset]) & 0x3FF) * 2)]);
            }
            return x;
        };
        const uint32_t tiles = 0x800000;
        const int group0 = 0x20 * (which + 1);
        // Faixas de linhas com o mesmo scroll horizontal e na mesma linha de tiles
        for (int ly = 0; ly < kH;) {
            const uint32_t sx = lineX(ly);
            const uint32_t y = (static_cast<uint32_t>(ly + kFirstLine) + scrollY) & mapMask;
            const int l0 = static_cast<int>(y & (size - 1));
            int band = size - l0;
            if (ly + band > kH) {
                band = kH - ly;
            }
            if (rowScroll) {
                int n = 1;
                while (n < band && lineX(ly + n) == sx) {
                    n++;
                }
                band = n;
            }
            if (ly + band <= g_bandFrom || ly >= g_bandTo) { ly += band; continue; }
            const uint32_t row = y >> shift;
            const uint32_t firstX = (static_cast<uint32_t>(kFirstColumn) + sx) & mapMask;
            int out = -static_cast<int>(firstX & (size - 1));
            uint32_t column = firstX >> shift;
            for (; out < kW; out += size, column = (column + 1) & 63) {
                uint32_t index;
                switch (which) {
                case 0: index = (row & 0x1F) + (column << 5) + ((row & 0x20) << 6); break;
                case 1: index = (row & 0x0F) + (column << 4) + ((row & 0x30) << 6); break;
                default: index = (row & 0x07) + (column << 3) + ((row & 0x38) << 6); break;
                }
#if defined(CPS2RECOMP_N64) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
                typedef uint32_t Word32 __attribute__((may_alias, aligned(4)));
                const uint32_t entry = *reinterpret_cast<const Word32 *>(&map[index * 4]);
                uint32_t code = entry >> 16;
                const uint16_t attr = static_cast<uint16_t>(entry);
#else
                uint32_t code = W16(&map[index * 4]);
                const uint16_t attr = W16(&map[index * 4 + 2]);
#endif
                if (g_bitsOnly && !SpriteCovered(out, ly, size, band)) continue;
                const bool flipX = attr & 0x20, flipY = attr & 0x40;
                const int group = static_cast<int>(attr & 0x1F) + group0;
                const int t0 = flipY ? size - l0 - band : l0;
                g_stats->tiles++;
                if (which == 0) {
                    const uint32_t at = tiles + code * 64;
                    const int half = (column & 1) ? 1 : 0;
                    if (at + 64 > g_gfxSize || Empty(at, 64, half)) {
                        continue;
                    }
                    if (const uint8_t *tex = Fetch(g_pool8, at)) {
                        BlitList(tex, 16, 8, 8, group, out, ly, 8, band, half * 8, t0, flipX, flipY);
                    }
                } else if (which == 1) {
                    const uint32_t at = tiles + code * 128;
                    if (at + 128 > g_gfxSize || Empty(at, 128, -1)) {
                        continue;
                    }
                    if (const uint8_t *tex = Fetch(g_pool16, at)) {
                        BlitList(tex, 16, 16, 8, group, out, ly, 16, band, 0, t0, flipX, flipY);
                    }
                } else {
                    code &= 0x3FFF;
                    const uint32_t at = tiles + code * 512;
                    if (at + 512 > g_gfxSize || Empty(at, 512, -1)) {
                        continue;
                    }
                    if (const uint8_t *tex = Fetch(g_pool32, at)) {
                        BlitList(tex, 32, 32, 16, group, out, ly, 32, band, 0, t0, flipX, flipY);
                    }
                }
            }
            ly += band;
        }
        ListFlush(); // (o plano inteiro num comando do RSP; antes de qualquer outro comando do rdpq)
    }

    // Um tile inteiro (tamanho code: 0 = 8x8 numa tira de 16x8, 1 = 16x16, 2 = 32x32), dentro do alvo: so escreve a entrada
    // da lista do RSP (rsp_tiles.S), sem os cortes e casos do BlitList
    // Uma entrada nova da lista (16 bytes, uma linha do cache de dados): a linha e criada sem ler a RDRAM, pois vai ser
    // escrita inteira
    static inline uint32_t *NewEntry(uint32_t *e) {
#ifdef CPS2RECOMP_N64
        asm volatile("cache 0x0D, 0(%0)" : : "r"(e));
#endif
        return e;
    }
    static inline void PutTile(const uint8_t *tex, unsigned code, int size, int group, int x, int y, int s0, bool flipX, bool flipY) {
#ifdef CPS2RECOMP_N64
        if (g_listUsed >= kListCap) { ListFull(); }
        uint32_t *e = NewEntry(g_list + g_listUsed++ * 4);
        e[0] = uint32_t(group) << 24 | uint32_t((x + size) * 4) << 12 | uint32_t((y + size) * 4);
        e[1] = code << 30 | uint32_t(flipY) << 25 | uint32_t(flipX) << 24 | uint32_t(x * 4) << 12 | uint32_t(y * 4);
        e[2] = uint32_t((flipX ? s0 + size - 1 : s0) * 32) << 16 | uint32_t(flipY ? (size - 1) * 32 : 0);
        e[3] = PhysicalAddr(tex);
#endif
    }
    // (a lista do quadro acabou: o RDP termina o que ja tem e ela recomeca)
    static __attribute__((noinline)) void ListFull() {
        ListFlush();
        rspq_wait();
        g_listUsed = g_listStart = 0;
    }

    // ===== Os tres cenarios como imagens na RAM =====
    // Cada cenario tem uma imagem RGBA16 que guarda os tiles visiveis dele, no lugar que ocupam no mapa (modulo o tamanho
    // da imagem). So e desenhado o tile que mudou: o que entrou pela rolagem, o que o jogo trocou no mapa e os que usam um
    // grupo de cores que mudou. Na tela o cenario e copiado em pedacos de ate 4 KB (o tamanho da TMEM) no modo de copia,
    // so nas linhas e colunas em que ha alguma coisa; com rolagem por linha, cada linha e copiada do seu lugar.
    // (As imagens ocupam 1 MB: cabem desde que so fica na RAM o codigo que o jogo usa, runtime/cold_n64.h. Antes o
    // cenario que se movia era desenhado tile a tile todo quadro, e o de rolagem por linha, linha a linha de cada tile.)
    struct MapImage {
        surface_t surf;
        int shift, cols, rows;    // (tile de 1 << shift pontos; celulas da imagem, potencias de 2)
        uint32_t *entry;          // (por celula: o que o mapa pedia quando ela foi desenhada)
        uint16_t *version;        // (e a versao das cores do grupo dela)
        uint8_t *blank;           // (celula toda transparente)
        uint32_t base, firstColumn, firstRow, palette, frame;
        bool valid, byLine;
        int16_t from[kH / 8 + 2], to[kH / 8 + 2]; // (por linha de tiles da tela: as colunas da tela com algum tile)
    };
    static inline MapImage g_image[3];
    static inline uint32_t g_imageTiles = 0, g_imageCopies = 0;
    static constexpr uint32_t kUnset = 0xFFFFFFFFu;

    static void ImageInit() {
        static constexpr int kCols[3] = {64, 64, 16}, kRows[3] = {32, 16, 8};
        for (int w = 0; w < 3; w++) {
            MapImage &m = g_image[w];
            m.shift = 3 + w; m.cols = kCols[w]; m.rows = kRows[w];
            m.surf = surface_alloc(FMT_RGBA16, m.cols << m.shift, m.rows << m.shift);
            assertf(m.surf.buffer, "sem RAM para a imagem do cenario %d", w);
            const int cells = m.cols * m.rows;
            m.entry = new uint32_t[cells]; m.version = new uint16_t[cells](); m.blank = new uint8_t[cells]();
            for (int c = 0; c < cells; c++) m.entry[c] = kUnset;
        }
        for (auto &list : g_depthList) list = static_cast<uint32_t *>(memalign(16, kDepthCap * 16));
        g_copyList = static_cast<uint32_t *>(memalign(16, kCopyWords * 4));
    }
    static uint32_t MapIndex(int which, uint32_t row, uint32_t column) {
        switch (which) {
        case 0: return (row & 0x1F) + (column << 5) + ((row & 0x20) << 6);
        case 1: return (row & 0x0F) + (column << 4) + ((row & 0x30) << 6);
        default: return (row & 0x07) + (column << 3) + ((row & 0x38) << 6);
        }
    }
    // A rolagem horizontal da linha ly da tela (o cenario 1 pode ter uma por linha)
    static uint32_t LineX(const NativeBoard &v, int which, int ly) {
        uint32_t x = kFirstColumn + v.cpsA[kScroll1X + which * 2];
        if (which == 1 && (v.cpsA[kVideoControl] & 1)) {
            const uint32_t other = (static_cast<uint32_t>(v.cpsA[kOtherBase]) * 256) & ~0x7FFu & 0x3FFFF;
            x += W16(&v.videoRam[other + (((ly + kFirstLine + v.cpsA[kRowScrollOffset]) & 0x3FF) * 2)]);
        }
        return x;
    }

    // Poe na imagem os tiles visiveis que mudaram
    template <int which> static void ImageUpdate(NativeBoard &v) {
        MapImage &m = g_image[which];
        const int T = 1 << m.shift;
        const uint32_t base = (static_cast<uint32_t>(v.cpsA[kScroll1Base + which]) * 256) & ~0x3FFFu & 0x3FFFF;
        const uint8_t *map = &v.videoRam[base];
        const uint32_t mapWidth = 64u << m.shift;
        const uint32_t px = LineX(v, which, 0) & (mapWidth - 1), py = kFirstLine + v.cpsA[kScroll1X + which * 2 + 1];
        const uint32_t c0 = px >> m.shift, r0 = (py >> m.shift) & 63;
        const int fineY = int(py & uint32_t(T - 1)), rows = (kH >> m.shift) + 1; // (com a rolagem fina pode entrar mais uma)
        const bool byLine = which == 1 && (v.cpsA[kVideoControl] & 1);
        const bool all = !m.valid || byLine || m.byLine || m.base != base || m.firstColumn != c0 || m.firstRow != r0 ||
                         m.palette != g_planePalVersion[which];
        const uint8_t bit = static_cast<uint8_t>(1u << which);
        uint8_t *dirty = &cps2recomp::native::g_videoDirty[base >> 8];
        uint8_t written[64];
        bool any = false;
        for (unsigned b = 0; b < 64; ++b) {
            written[b] = dirty[b] & bit;
            if (written[b]) { dirty[b] &= static_cast<uint8_t>(~bit); any = true; }
        }
        if (!all && !any) return;
        m.valid = true; m.byLine = byLine; m.base = base; m.firstColumn = c0; m.firstRow = r0; m.palette = g_planePalVersion[which];

        const int group0 = 0x20 * (which + 1);
        struct Cell { uint8_t x, y; };
        // (em metades de ate 512 pontos: as coordenadas do RDP vao ate 1023)
        static Cell changed[2][64 * 32];
        unsigned count[2] = {};
        const int halfShift = which == 2 ? 4 : which == 1 ? 5 : 6;
        for (int j = 0; j < rows; j++) {
            // as colunas do mapa que a linha de tiles mostra
            uint32_t first = c0;
            int columns = (kW >> m.shift) + 1;
            if (byLine) {
                const uint32_t ref = LineX(v, which, std::max(0, j * T - fineY)) & (mapWidth - 1);
                int low = 0, high = 0;
                for (int ly = std::max(0, j * T - fineY), end = std::min(kH, (j + 1) * T - fineY); ly < end; ly++) {
                    int d = int((LineX(v, which, ly) - ref) & (mapWidth - 1));
                    if (d >= int(mapWidth / 2)) d -= int(mapWidth);
                    low = std::min(low, d); high = std::max(high, d);
                }
                const int left = int(ref) + low, right = int(ref) + high + kW - 1;
                first = uint32_t(left >> m.shift) & 63;
                columns = (right >> m.shift) - (left >> m.shift) + 1;
            }
            columns = std::min(columns, m.cols);
            const uint32_t row = (r0 + uint32_t(j)) & 63;
            const int cy = int(row) & (m.rows - 1);
            const uint32_t rowIndex = MapIndex(which, row, 0);
            const int columnShift = 5 - which; // (o mapa anda por colunas: MapIndex)
            int from = -1, to = -1;
            for (int k = 0; k < columns; k++) {
                const uint32_t column = (first + uint32_t(k)) & 63;
                const int cx = int(column) & (m.cols - 1), cell = cy * m.cols + cx;
                const uint32_t index = rowIndex + (column << columnShift);
                if (all || written[index >> 6]) {
#if defined(CPS2RECOMP_N64) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
                    typedef uint32_t Word32 __attribute__((may_alias, aligned(4)));
                    const uint32_t entry = *reinterpret_cast<const Word32 *>(&map[index * 4]);
#else
                    const uint32_t entry = uint32_t(W16(&map[index * 4])) << 16 | W16(&map[index * 4 + 2]);
#endif
                    const uint16_t version = g_groupVersion[group0 + (entry & 0x1F)];
                    if (m.entry[cell] != entry || (!m.blank[cell] && m.version[cell] != version)) {
                        const bool wasBlank = m.entry[cell] != kUnset && m.blank[cell];
                        const uint32_t at = TileAt(which, entry >> 16);
                        const int bytes = 64 << which;
                        const bool blank = at + (which == 2 ? 512 : bytes) > g_gfxSize ||
                                           Empty(at, which == 2 ? 512 : bytes, which == 0 ? int(column & 1) : -1);
                        m.entry[cell] = entry; m.version[cell] = version; m.blank[cell] = blank;
                        if (!(blank && wasBlank)) { const int h = cx >> halfShift; changed[h][count[h]++] = {uint8_t(cx), uint8_t(cy)}; }
                    }
                }
                if (!m.blank[cell]) { if (from < 0) from = k; to = k + 1; }
            }
            if (byLine) { m.from[j] = from < 0 ? 0 : 0; m.to[j] = from < 0 ? 0 : kW; continue; }
            const int fineX = int(px & uint32_t(T - 1));
            m.from[j] = int16_t(from < 0 ? 0 : std::max(0, from * T - fineX));
            m.to[j] = int16_t(from < 0 ? 0 : std::min(kW, to * T - fineX));
        }
        if (!count[0] && !count[1]) return;
        g_imageTiles += count[0] + count[1];
        const int oldTop = g_top;
        const unsigned mark = g_priorityMark;
        g_priorityMark = 0;
        ListFlush();
        for (int h = 0; h < 2; h++) {
            const Cell *cells = changed[h];
            const unsigned n = count[h];
            if (!n) continue;
            surface_t part = surface_make_sub(&m.surf, h * 512, 0, std::min(m.cols << m.shift, 512), m.rows << m.shift);
            rdpq_set_color_image(&part);
            rdpq_set_scissor(0, 0, part.width, part.height);
            rdpq_set_mode_fill(RGBA32(0, 0, 0, 0));
            const int firstColumn = h << halfShift;
            for (unsigned i = 0; i < n;) { // (celulas vizinhas na lista, num retangulo so)
                const unsigned x = cells[i].x, y = cells[i].y;
                unsigned w = 1;
                while (i + w < n && cells[i + w].x == x + w && cells[i + w].y == y) w++;
                rdpq_fill_rectangle((int(x) - firstColumn) * T, int(y) * T, (int(x + w) - firstColumn) * T, int(y + 1) * T);
                i += w;
            }
            g_top = 0;
            ResetGpuState();
            rdpq_set_scissor(0, 0, part.width, part.height);
            for (unsigned i = 0; i < n; i++) {
                const int cx = cells[i].x, cy = cells[i].y, cell = cy * m.cols + cx;
                if (m.blank[cell]) continue;
                const uint32_t entry = m.entry[cell], at = TileAt(which, entry >> 16);
                const bool flipX = entry & 0x20, flipY = entry & 0x40;
                const int group = group0 + int(entry & 0x1F), x = (cx - firstColumn) * T, y = cy * T;
                Pool &pool = which == 0 ? g_pool8 : which == 1 ? g_poolMap : g_pool32;
                PutTile(Fetch<true>(pool, at), unsigned(which), T, group, x, y, which == 0 ? (cx & 1) * 8 : 0, flipX, flipY);
            }
            ListFlush();
        }
        g_priorityMark = mark;
        g_top = oldTop;
        rdpq_set_color_image(g_target);
        ResetGpuState();
    }
    static uint32_t TileAt(int which, uint32_t code) {
        return 0x800000u + (which == 2 ? (code & 0x3FFF) * 512 : code * (64u << which));
    }

    // Copia para a tela as linhas y0..y1, colunas x0..x1, com a rolagem horizontal sx (a imagem da a volta nos dois
    // sentidos). Os comandos do RDP sao escritos prontos numa lista do quadro: com uma rolagem por linha sao mais de 224
    // copias, e pelas funcoes da rdpq so escreve-las custava 6 ms.
    static constexpr unsigned kCopyWords = 12 * 1024;
    static inline uint32_t *g_copyList = nullptr;
    static inline unsigned g_copyUsed = 0, g_copySent = 0;
    static inline int g_copyHalf = -1, g_copyWidth = -1; // (metade da imagem apontada como textura; largura do descritor)
    static void CopyFlush() {
        if (g_copyUsed == g_copySent) return;
        uint32_t *first = g_copyList + g_copySent;
        const unsigned bytes = (g_copyUsed - g_copySent) * 4;
        data_cache_hit_writeback(first, bytes);
        rdpq_exec(first, int(bytes));
        __rdpq_autosync_use(AUTOSYNC_PIPE | AUTOSYNC_TILES | AUTOSYNC_TMEMS);
        g_copySent = g_copyUsed;
        g_copyHalf = g_copyWidth = -1;
    }
    static void ImageCopy(const MapImage &m, uint32_t sx, uint32_t sy, int x0, int x1, int y0, int y1) {
        const int W = m.cols << m.shift, H = m.rows << m.shift;
        while (x0 < x1) {
            int s = int((sx + uint32_t(x0)) & uint32_t(W - 1));
            const int w = std::min(x1 - x0, W - s), half = s >= 512 ? 1 : 0;
            // (a carga comeca em multiplo de 8 bytes: o RDP pode travar com linhas longas que comecam 2, 4 ou 6 bytes adiante)
            const int skew = s & 3, pitch = ((w + skew) * 2 + 7) / 8;
            const int lines = 512 / pitch; // (a TMEM tem 512 palavras de 8 bytes)
            assertf(g_copyUsed + 6 + unsigned((y1 - y0) / lines + 3) * 10 <= kCopyWords, "lista de copias dos cenarios cheia");
            uint32_t *c = g_copyList + g_copyUsed;
            if (half != g_copyHalf || pitch != g_copyWidth) { // (as coordenadas do RDP vao ate 1023: a segunda metade tem base propria)
                g_copyHalf = half; g_copyWidth = pitch;
                *c++ = 0xE7000000; *c++ = 0;                                                  // SYNC_PIPE
                *c++ = 0xFD100000 | uint32_t(W - 1); *c++ = PhysicalAddr(m.surf.buffer) + uint32_t(half) * 1024; // SET_TEXTURE_IMAGE
                *c++ = 0xE8000000; *c++ = 0;                                                  // SYNC_TILE
                *c++ = 0xF5100000 | uint32_t(pitch) << 9; *c++ = 0;                          // SET_TILE 0, RGBA16, TMEM 0
            }
            s -= half * 512;
            for (int y = y0; y < y1;) {
                const int t = int((sy + uint32_t(y)) & uint32_t(H - 1)), h = std::min(std::min(y1 - y, H - t), lines);
                *c++ = 0xE6000000; *c++ = 0;                                                  // SYNC_LOAD
                *c++ = 0xE8000000; *c++ = 0;                                                  // SYNC_TILE
                *c++ = 0xF4000000 | uint32_t((s - skew) * 4) << 12 | uint32_t(t * 4);        // LOAD_TILE
                *c++ = uint32_t((s + w - 1) * 4) << 12 | uint32_t((t + h - 1) * 4);
                *c++ = 0xE4000000 | uint32_t((x0 + w - 1) * 4) << 12 | uint32_t((kTop + y + h - 1) * 4); // TEXTURE_RECTANGLE
                *c++ = uint32_t(x0 * 4) << 12 | uint32_t((kTop + y) * 4);
                *c++ = uint32_t(s * 32) << 16 | uint32_t(t * 32);
                *c++ = 4u << 26 | 1u << 10;                                                  // (copia: 4 pontos por ciclo)
                y += h;
            }
            g_copyUsed = unsigned(c - g_copyList);
            x0 += w;
        }
    }
    static void PlaneUpdate(NativeBoard &v, int which) { // (uma vez por quadro)
        MapImage &m = g_image[which];
        if (m.frame == g_frameStart && m.valid) return;
        m.frame = g_frameStart;
        if (which == 0) ImageUpdate<0>(v); else if (which == 1) ImageUpdate<1>(v); else ImageUpdate<2>(v);
    }
    static void DrawPlane(NativeBoard &v, int which) {
        struct BackgroundTiming {
            const uint32_t start = get_ticks_us();
            ~BackgroundTiming() { g_stats->backgroundUs += get_ticks_us() - start; }
        } timing;
        ListFlush(); // (os sprites ja na lista vao antes)
        const MapImage &m = g_image[which];
        PlaneUpdate(v, which);
        const uint32_t sy = kFirstLine + v.cpsA[kScroll1X + which * 2 + 1];
        const int T = 1 << m.shift, fineY = int(sy & uint32_t(T - 1)), rows = (fineY + kH + T - 1) >> m.shift;
        const int top = ClipY0(), bottom = ClipY1();
        rdpq_set_mode_copy(true);
        rdpq_set_scissor(0, kTop + top, kW, kTop + bottom);
        for (int j = 0; j < rows;) {
            if (m.from[j] >= m.to[j]) { j++; continue; }
            int from = m.from[j], to = m.to[j], e = j + 1;
            while (e < rows && m.from[e] < m.to[e]) { from = std::min<int>(from, m.from[e]); to = std::max<int>(to, m.to[e]); e++; }
            const int y0 = std::max(top, j * T - fineY), y1 = std::min(bottom, e * T - fineY);
            if (!m.byLine) {
                if (y0 < y1) ImageCopy(m, LineX(v, which, 0), sy, from, to, y0, y1);
            } else {
                for (int y = y0; y < y1;) {
                    const uint32_t x = LineX(v, which, y);
                    int n = 1;
                    while (y + n < y1 && LineX(v, which, y + n) == x) n++;
                    ImageCopy(m, x, sy, from, to, y, y + n);
                    y += n;
                }
            }
            ++g_imageCopies;
            j = e;
        }
        CopyFlush();
        ResetGpuState();
        if (g_priorityMark) { // (sprites de prioridade irregular precisam dos bits de opacidade do cenario, onde ha sprite)
            g_bitsOnly = true;
            Scroll(v, which);
            g_bitsOnly = false;
        }
    }

    enum class Ownership : uint8_t { Hidden, Full, Covered, Partial };

    struct Obj {
        int16_t x, y;
        uint32_t at;
        uint8_t mask, group;
        bool flipX, flipY;
        uint8_t depth;
        Ownership ownership = Ownership::Hidden;
        uint16_t obj = 0; // (o objeto do CPS-2 de onde o tile veio: a ordem de posse, no caminho com Z-buffer)
    };
    static_assert(sizeof(Obj)==16,"Object queue must not waste padding per tile");
    // Exact RDP insertion positions: these masks are ORs of all layers above that position.
    static unsigned HardwareDepth(uint32_t mask){
        switch(mask){case 0xfe:return 0;case 0xfc:return 1;case 0xf0:return 2;case 0:return 3;case 255:return 5;default:return 4;}
    }

    // Os sprites do quadro direto nas listas do RSP, uma por profundidade (0..3), na ordem da lista do jogo. Desenhar as
    // camadas de tras para a frente ja da o pixel do CPS-2 sempre que nenhum tile cobre outro anterior da lista que esteja
    // numa profundidade mais a frente (a posse e de quem vem depois na lista, mesmo atras de um cenario). Medido no PC em
    // todas as fases, isso quase nunca acontece. Devolve falso quando acontece (ou com prioridade irregular): so nesses
    // quadros o caminho com a posse pixel a pixel (Draw) e necessario.
    static constexpr unsigned kDepthCap = 1024;
    static inline uint32_t *g_depthList[4] = {};
    static inline unsigned g_depthCount[4] = {};
    static bool QueueSprites(const NativeBoard &v, const uint32_t (&masks)[8], Stats &stats) {
        uint8_t sortOf[8];
        for (int n = 0; n < 8; n++) sortOf[n] = static_cast<uint8_t>(HardwareDepth(masks[n]));
        // So ha o que conferir se algum objeto esta mais atras que um anterior
        bool check = false;
        for (int i = 0, most = 0; i <= v.lastObject; i += 4) {
            const int sort = sortOf[v.objects[i] >> 13];
            if (sort == 4) return false;
            if (sort < most || sort == 5) { check = true; if (sort == 5) continue; }
            most = std::max(most, sort);
        }
        constexpr int kCellsX = kW / 16 + 2, kCellsY = kH / 16 + 2;
        static uint8_t front[kCellsY * kCellsX]; // (a maior profundidade + 1 ja posta em cada celula de 16x16)
        // (e, por celula, a lista dos tiles ancorados nela: dois tiles so se tocam se as celulas deles sao vizinhas)
        struct Node { int16_t x, y; uint16_t next; uint8_t sort; };
        static uint16_t head[kCellsY * kCellsX];
        static Node node[2048];
        unsigned nodes = 1;
        if (check) { memset(front, 0, sizeof front); memset(head, 0, sizeof head); }
        const uint16_t *regs = v.objectRegs;
        const int xOffset = 64 - regs[kObjXOffset], yOffset = 16 - regs[kObjYOffset];
        unsigned count[4] = {};
        for (int i = 0; i <= v.lastObject; i += 4) {
            int x = v.objects[i], y = v.objects[i + 1];
            const unsigned sort = sortOf[x >> 13];
            const uint32_t code = v.objects[i + 2] + ((y & 0x6000u) << 3);
            const uint16_t attr = v.objects[i + 3];
            if (attr & 0x80) { x += regs[kObjXOffset]; y += regs[kObjYOffset]; }
            const int across = ((attr >> 8) & 0x0F) + 1, down = ((attr >> 12) & 0x0F) + 1;
            const bool flipX = attr & 0x20, flipY = attr & 0x40;
            const uint32_t head0 = uint32_t(attr & 0x1F) << 24, head1 = 1u << 30 | uint32_t(flipY) << 25 | uint32_t(flipX) << 24;
            for (int ty = 0; ty < down; ty++) {
                const int sy = ((y + ty * 16 + yOffset) & 0x3FF) - kFirstLine;
                if (sy <= -16 || sy >= kH) continue;
                for (int tx = 0; tx < across; tx++) {
                    const int sx = ((x + tx * 16 + xOffset) & 0x3FF) - kFirstColumn;
                    if (sx <= -16 || sx >= kW) continue;
                    uint32_t tile;
                    if (across == 1 && down == 1) {
                        tile = code;
                    } else {
                        const int cx = flipX ? across - 1 - tx : tx, cy = flipY ? down - 1 - ty : ty;
                        tile = (!flipX && !flipY) ? (code & ~0xFu) + ((code + cx) & 0xF) + 0x10 * cy : code + cx + 0x10 * cy;
                    }
                    const uint32_t at = tile * 128;
                    if (at + 128 > g_gfxSize || Empty(at, 128, -1)) continue;
                    if (check) {
                        const int gx = (sx + 16) >> 4, gy = (sy + 16) >> 4;
                        uint8_t *cell = &front[gy * kCellsX + gx];
                        const int right = (sx & 15) && gx + 1 < kCellsX ? 1 : 0, below = (sy & 15) && gy + 1 < kCellsY ? kCellsX : 0;
                        const uint8_t mine = static_cast<uint8_t>(sort == 5 ? 0 : sort + 1);
                        if (cell[0] > mine || cell[right] > mine || cell[below] > mine || cell[below + right] > mine) {
                            // (a celula acusou: ha mesmo um tile mais a frente, ja posto, encostando neste?)
                            for (int ny = std::max(0, gy - 1); ny <= std::min(kCellsY - 1, gy + 1); ny++) {
                                for (int nx = std::max(0, gx - 1); nx <= std::min(kCellsX - 1, gx + 1); nx++) {
                                    for (unsigned k = head[ny * kCellsX + nx]; k; k = node[k].next) {
                                        if (node[k].sort < mine) continue; // (mine = profundidade + 1)
                                        const int dx = node[k].x - sx, dy = node[k].y - sy;
                                        if (dx > -16 && dx < 16 && dy > -16 && dy < 16) return false;
                                    }
                                }
                            }
                        }
                        if (sort != 5) {
                            if (nodes == sizeof node / sizeof node[0]) return false;
                            uint16_t &first = head[gy * kCellsX + gx];
                            node[nodes] = {int16_t(sx), int16_t(sy), first, uint8_t(sort)};
                            first = uint16_t(nodes++);
                        }
                        if (cell[0] < mine) cell[0] = mine;
                        if (cell[right] < mine) cell[right] = mine;
                        if (cell[below] < mine) cell[below] = mine;
                        if (cell[below + right] < mine) cell[below + right] = mine;
                    }
                    if (sort == 5) continue;
                    if (count[sort] >= kDepthCap) return false;
                    uint32_t *e = NewEntry(g_depthList[sort] + count[sort]++ * 4);
                    const int left = sx < 0 ? 0 : sx, top = sy + kTop; // (kTop = 8: so o topo da tela pode ficar negativo)
                    const int cutX = left - sx, cutY = top < 0 ? -top : 0;
                    e[0] = head0 | uint32_t((sx + 16) * 4) << 12 | uint32_t((top + 16) * 4);
                    e[1] = head1 | uint32_t(left * 4) << 12 | uint32_t((top + cutY) * 4);
                    e[2] = uint32_t(flipX ? 15 - cutX : cutX) << 21 | uint32_t((flipY ? 15 - cutY : cutY) * 32);
                    e[3] = PhysicalAddr(Fetch<true>(g_pool16, at));
                }
            }
        }
        for (int d = 0; d < 4; d++) { g_depthCount[d] = count[d]; stats.queued += count[d]; }
        return true;
    }
    static void SendSprites(unsigned depth) {
        const unsigned n = g_depthCount[depth];
        if (!n) return;
#ifdef CPS2RECOMP_N64
        ddsom::AudioPoll();
        data_cache_hit_writeback(g_depthList[depth], n * 16);
        rspq_write(g_tilesOvl, 0, n, PhysicalAddr(g_depthList[depth]), PhysicalAddr(g_tlut));
        __rdpq_autosync_use(AUTOSYNC_PIPE | AUTOSYNC_TILES | AUTOSYNC_TMEMS);
#endif
        ForgetTmem();
    }

    static inline uint32_t g_ownershipFrames = 0; // (quadros que precisaram da posse pixel a pixel)
    static void Draw(NativeBoard &v, Stats &stats) {
        g_stats = &stats;
        g_frame++;
        g_frameStart = g_frame; // (os trechos de quadros anteriores ja foram desenhados: main.cpp so chega aqui com buffer livre)
        g_fetchSinceCheckpoint = 0;
#ifdef CPS2RECOMP_N64
        g_checkpointCount = 0;
#endif
        g_copyUsed = g_copySent = 0;
        g_listUsed = g_listStart = 0; // (o quadro anterior ja foi desenhado: main.cpp so chega aqui com um buffer livre)
        const uint32_t t0 = get_ticks_us();

        // Paletas: convertidas para RGBA5551 so quando o jogo entrega uma paleta nova (a conta do hardware:
        // nivel * 0x11 * brilho / 0x2D, por tabela)
        static uint8_t level[16][16];
        static bool ready = false;
        if (!ready) {
            for (unsigned br = 0; br < 16; br++)
                for (unsigned lv = 0; lv < 16; lv++) level[br][lv] = static_cast<uint8_t>(lv * 0x11 * (0x0F + (br << 1)) / 0x2D);
            ready = true;
        }
        if (v.paletteChanged) {
            // (only the colors that changed since the last conversion; the rest of g_tlut is already right)
            static uint16_t converted[0xC00];
            static bool first = true;
            int firstChanged = 0xC00, lastChanged = -1;
            bool planeChanged[3] = {};
            int lastGroup = -1;
            // so as paginas de 0x200 cores que a placa marcou como mudadas (todas na primeira vez)
            const unsigned pages = first ? 0x3Fu : v.palettePagesChanged;
            v.palettePagesChanged = 0;
            for (int n = 0; n < 0xC00; n++) {
                if (!(pages & (1u << (n >> 9)))) { n |= 0x1FF; continue; }
                const uint16_t c = v.palette[n];
                if (!first && c == converted[n]) continue;
                converted[n] = c;
                if (n >= 0x200 && n < 0x800) planeChanged[(n >> 9) - 1] = true;
                if (n < 0xC00 && lastGroup != (n >> 4)) { lastGroup = n >> 4; ++g_groupVersion[lastGroup]; }
                if (n < firstChanged) firstChanged = n;
                lastChanged = n;
                const uint8_t *row = level[c >> 12];
                const uint32_t r = row[(c >> 8) & 0xF], g = row[(c >> 4) & 0xF], b = row[c & 0xF];
                g_tlut[n] = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | ((n & 15) == 15 ? 0 : 1));
            }
            if (planeChanged[0]) g_planePalVersion[0]++;
            if (planeChanged[1]) g_planePalVersion[1]++;
            if (planeChanged[2]) g_planePalVersion[2]++;
            v.paletteChanged = false;
            first = false;
            if (lastChanged >= firstChanged) {
                uint8_t *from = reinterpret_cast<uint8_t *>(g_tlut + firstChanged);
                data_cache_hit_writeback(from, (lastChanged - firstChanged + 1) * 2);
            }
        }
        for (int s = 0; s < 16; s++) {
            g_tlutGroup[s] = -1;
            g_tlutUsed[s] = 0;
        }
        for (int k = 0; k <= kTmemSlots; k++) { g_tmemTex[k] = nullptr; g_tmemUsed[k] = 0; }
        for (int k = 0; k < 256; k++) g_tmemHead[k] = 0; 
        for (int g = 0; g < 0xC0; g++) g_groupSlot[g] = -1;
        g_lastSlot = -1;
        g_lastPalette = -1;
        g_lastWidth = g_lastHeight = g_lastStride = 0;

        // So a area do CPS-2 (384x224): o que passa dela nao entra nas margens
        rdpq_set_scissor(0, kTop, kW, kTop + kH);

        // Fundo: a cor 0xBFF
        const uint16_t bd = g_tlut[0xBFF] | 1;
        rdpq_set_mode_fill(color_from_packed16(bd));
        rdpq_fill_rectangle(0, kTop, kW, kTop + kH);

        rdpq_set_mode_standard();
        rdpq_mode_tlut(TLUT_RGBA16);
        rdpq_mode_alphacompare(1);
        rdpq_mode_filter(FILTER_POINT);

        // Ordem das camadas e mascaras de prioridade (RenderLineAs)
        const uint16_t control = v.cpsB[0x26 / 2]; // (o controle de camadas do CPS-B da placa)
        const uint16_t videoControl = v.cpsA[kVideoControl];
        unsigned l0 = (control >> 6) & 3, l1 = (control >> 8) & 3, l2 = (control >> 10) & 3, l3 = (control >> 12) & 3;
        unsigned p0 = (v.priorityControl >> (4 * l0)) & 0xF, p1 = (v.priorityControl >> (4 * l1)) & 0xF;
        unsigned p2 = (v.priorityControl >> (4 * l2)) & 0xF, p3 = (v.priorityControl >> (4 * l3)) & 0xF;
        if (l0 == 0) { l0 = l1; l1 = 0; p0 = p1; }
        if (l1 == 0) { l1 = l2; l2 = 0; p1 = p2; }
        if (l2 == 0) { l2 = l3; l3 = 0; p2 = p3; }
        uint32_t masks[8] = {};
        {
            uint32_t mask0 = 0xAA, mask1 = 0xCC;
            if (p0 > p1) mask0 &= ~0x88u;
            if (p0 > p2) mask0 &= ~0xA0u;
            if (p1 > p2) mask1 &= ~0xC0u;
            masks[0] = 0xFF;
            for (unsigned n = 1; n < 8; n++) {
                if (n <= p0 && n <= p1 && n <= p2) { masks[n] = 0xFE; continue; }
                masks[n] = 0;
                if (n <= p0) masks[n] |= mask0;
                if (n <= p1) masks[n] |= mask1;
                if (n <= p2) masks[n] |= 0xF0;
            }
        }
        auto enabled = [&](unsigned layer) {
            if (g_hidePlanes) return false;
            switch (layer) {
            case 1: return (control & 0x02) != 0;
            case 2: return (control & 0x04) != 0 && (videoControl & 0x04) != 0;
            case 3: return (control & 0x08) != 0 && (videoControl & 0x08) != 0;
            default: return false;
            }
        };
        const unsigned order[3] = {l0, l1, l2};

        const bool simple = !g_hideSprites && ddsom::g_options.videoFastPaths && QueueSprites(v, masks, stats);
        // (as imagens dos cenarios enquanto os tiles dos sprites ainda chegam do cartucho)
        for (int n = 0; n < 3; n++) if (order[n] && enabled(order[n])) PlaneUpdate(v, int(order[n]) - 1);
        WaitTiles();
        if (simple) {
            const uint32_t t1 = get_ticks_us(), bg = stats.backgroundUs; // (a fila inclui as imagens dos cenarios)
            stats.queueUs += t1 - t0;
            g_priorityMark = 0;
            for (unsigned depth = 0; depth < 4; ++depth) {
                SendSprites(depth);
                if (depth < 3 && order[depth] && enabled(order[depth])) DrawPlane(v, int(order[depth]) - 1);
            }
            stats.spriteUs += (get_ticks_us() - t1) - (stats.backgroundUs - bg);
            stats.sceneUs += get_ticks_us() - t0;
            return;
        }

        // Objetos: uma passada, em 4 filas pela quantidade de camadas que ficam atras deles
#ifdef CPS2RECOMP_N64
        constexpr unsigned kQueueCap = 2048; // (tiles 16x16 de objetos por quadro: uma cena cheia usa poucas centenas)
#else
        constexpr unsigned kQueueCap = 16384;
#endif
        static Obj queue[kQueueCap];
        unsigned queued=0;
        {
            const uint16_t *regs = v.objectRegs;
            const int xOffset = 64 - regs[kObjXOffset];
            const int yOffset = 16 - regs[kObjYOffset];
            for (int i = 0; i <= v.lastObject; i += 4) {
                int x = v.objects[i];
                int y = v.objects[i + 1];
                const unsigned level = (x >> 13) & 7;
                const uint32_t mask = masks[level];
                // Invisible front objects still claim pixels, as the reference hardware rules require.
                int depth = 0;
                while (depth < 3 && !((mask >> (1u << depth)) & 1)) {
                    depth++;
                }
                const uint32_t code = v.objects[i + 2] + ((y & 0x6000u) << 3);
                const uint16_t attr = v.objects[i + 3];
                if (attr & 0x80) {
                    x += regs[kObjXOffset];
                    y += regs[kObjYOffset];
                }
                const int across = ((attr >> 8) & 0x0F) + 1, down = ((attr >> 12) & 0x0F) + 1;
                const bool flipX = attr & 0x20, flipY = attr & 0x40;
                for (int ty = 0; ty < down; ty++) {
                    const int sy = ((y + ty * 16 + yOffset) & 0x3FF) - kFirstLine;
                    if (sy <= -16 || sy >= kH) continue;
                    for (int tx = 0; tx < across; tx++) {
                        const int sx = ((x + tx * 16 + xOffset) & 0x3FF) - kFirstColumn;
                        if (sx <= -16 || sx >= kW) continue;
                        uint32_t tile;
                        if (across == 1 && down == 1) {
                            tile = code;
                        } else {
                            const int cx = flipX ? across - 1 - tx : tx;
                            const int cy = flipY ? down - 1 - ty : ty;
                            tile = (!flipX && !flipY) ? (code & ~0xFu) + ((code + cx) & 0xF) + 0x10 * cy : code + cx + 0x10 * cy;
                        }
                        const uint32_t at = tile * 128;
                        if (at + 128 > g_gfxSize || Empty(at, 128, -1) || queued >= kQueueCap) continue;
                        queue[queued++] = {static_cast<int16_t>(sx), static_cast<int16_t>(sy), at,static_cast<uint8_t>(mask),
                                                         static_cast<uint8_t>(attr & 0x1F), flipX, flipY,static_cast<uint8_t>(depth)};
                        queue[queued - 1].obj = static_cast<uint16_t>(i >> 2);
                    }
                }
            }
        }
        if (g_hideSprites) queued = 0;
        const uint32_t tQueued = get_ticks_us();
        stats.queueUs += tQueued - t0;
        stats.queued += queued;
        // Legacy depth buckets exist only to measure their cost; the accepted path retains exact ownership.
        if(!ddsom::g_options.accurateVideo){
            g_priorityMark=0;
            for(unsigned depth=0;depth<4;depth++){
                for(unsigned n=0;n<queued;n++){
                    const Obj&o=queue[n];if(o.depth!=depth||o.mask==255||Empty(o.at,128,-1))continue;
                    const uint8_t*tex=Fetch(g_pool16,o.at);
                    BlitList(tex,16,16,8,o.group,o.x,o.y,16,16,0,0,o.flipX,o.flipY);stats.objects++;
                }
                if(depth<3&&order[depth]&&enabled(order[depth]))DrawPlane(v,int(order[depth])-1);
            }
            stats.sceneUs+=get_ticks_us()-t0;return;
        }
        ++g_ownershipFrames;
        int minSpriteY = kH, maxSpriteY = 0;
        for (unsigned n = 0; n < queued; ++n) {
            const int y0 = queue[n].y < 0 ? 0 : queue[n].y;
            const int y1 = queue[n].y + 16 > kH ? kH : queue[n].y + 16;
            if (y0 < minSpriteY) minSpriteY = y0;
            if (y1 > maxSpriteY) maxSpriteY = y1;
        }
        // Only the CPU reads these masks. Allocate for the high-water mark of
        // visible tiles and use the exact renderer if the heap cannot grow.
        static uint16_t *owned = nullptr;
        static unsigned ownedTiles = 0;
        bool fast = ddsom::g_options.videoFastPaths && queued <= 4096;
        if (fast && queued > ownedTiles) {
            const size_t bytes = queued * 16 * sizeof(*owned);
            bool canGrow = true;
#ifdef CPS2RECOMP_N64
            heap_stats_t heap;
            sys_get_heap_stats(&heap);
            constexpr size_t audioReserve = 48 * 1024;
            canGrow = heap.free > 0 && size_t(heap.free) >= bytes + audioReserve;
#endif
            auto *grown = canGrow ? static_cast<uint16_t *>(std::realloc(owned, bytes)) : nullptr;
            if (grown) {
                owned = grown;
                ownedTiles = queued;
            } else {
                fast = false;
            }
        }
        if (!fast && minSpriteY < maxSpriteY) { // (o caminho exato abaixo le a posse em g_mask de todos os tiles)
            for (int y = minSpriteY; y < maxSpriteY; ++y) for (auto &m : g_mask[y]) m.c = 0;
        }
        stats.ownershipBytes = ownedTiles * 16 * sizeof(*owned);
        stats.ownershipFallback = ddsom::g_options.videoFastPaths && !fast;
        bool needBgMask = false;
        memset(g_spriteCells, 0, sizeof g_spriteCells);
        for(unsigned n=0;n<queued;n++){
            Obj &o = queue[n];
            if (fast) o.depth = HardwareDepth(o.mask);
            if (o.mask == 0 || o.mask == 255 || (fast && o.depth != 4)) continue;
            needBgMask=true;
            for(int gy=(o.y<0?0:o.y)/8;gy<((o.y+16>kH?kH:o.y+16)+7)/8;gy++)
                for(int gx=(o.x<0?0:o.x)/8;gx<((o.x+16>kW?kW:o.x+16)+7)/8;gx++)g_spriteCells[gy*(kW/8)+gx]=1;
        }
        if(fast){
            // Use g_priority[0..2] as temporary scratch for frontmost-claimer depth (b0, b1, valid)
            // during the back-to-front claim pass: if every occluded pixel of an ordinary sprite (d < 4)
            // was claimed by a frontmost ordinary sprite at depth >= d, that frontmost sprite will
            // unconditionally overwrite it on the RDP, avoiding software ResolvedRow + TMEM misses.
            // (as linhas de g_mask sao zeradas sob demanda no laco abaixo: g_rowGen)
            ++g_rowGenNow;
            // Quais tiles encostam em outro (caixas 16x16 com |dx|<16 e |dy|<16): so esses disputam pixels. Um tile
            // sozinho tem todos os seus pixels opacos visiveis e as marcas que ele deixaria nas mascaras nunca seriam
            // lidas por ninguem, entao pula o trabalho pixel a pixel abaixo (o resultado e o mesmo).
            static uint8_t touches[kQueueCap];
            static const uint8_t *texOf[kQueueCap]; // (o tile de cada objeto, achado na posse e reusado no desenho)
            const uint32_t tPrep = get_ticks_us();
            stats.ownPrepUs += tPrep - tQueued;
#ifndef DDSOM_CPU_OWNERSHIP
            // Sem prioridade irregular, a posse inteira vai para o Z-buffer do RDP (abaixo): todo tile entra nas duas
            // passadas e a busca de vizinhos e os grupos, que so separavam quem precisava de posse, nao sao necessarios.
            bool zAll = g_rspTiles && g_list != nullptr && queued > 0;
            for (unsigned n = 0; n < queued && zAll; ++n) if (queue[n].depth == 4) zAll = false;
#else
            constexpr bool zAll = false;
#endif
            if (zAll) {
                for (unsigned n = 0; n < queued; ++n) touches[n] = 1;
            } else {
                constexpr int kCellsX = (kW + 32) / 16, kCellsY = (kH + 32) / 16;
                // Tiles por celula de 16x16 em arrays compactos (x, y, profundidade, indice) ordenados por celula: a busca de
                // vizinhos le ~4 KB contiguos em vez de saltar pela fila de objetos (16 KB, o dobro do cache de dados)
                struct Pt { int16_t x, y; uint16_t n; uint8_t d, pad; };
                static uint16_t cellStart[kCellsX * kCellsY + 1];
                // (no espaco das linhas de posse, que so sao escritas depois desta busca: queued * 32 bytes, Pt tem 8)
                static_assert(sizeof(Pt) * 4 <= 16 * sizeof(*owned), "Pt cabe nas linhas de posse");
                Pt *const pts = reinterpret_cast<Pt *>(owned);
                for (int c = 0; c <= kCellsX * kCellsY; ++c) cellStart[c] = 0;
                for (unsigned n = 0; n < queued; ++n) {
                    touches[n] = 0;
                    const int cx = (queue[n].x + 16) >> 4, cy = (queue[n].y + 16) >> 4;
                    if (cx < 0 || cy < 0 || cx >= kCellsX || cy >= kCellsY) { touches[n] = 1; continue; } // (fora da grade: caminho exato)
                    ++cellStart[cy * kCellsX + cx + 1];
                }
                for (int c = 0; c < kCellsX * kCellsY; ++c) cellStart[c + 1] += cellStart[c];
                {
                    static uint16_t fill[kCellsX * kCellsY];
                    for (int c = 0; c < kCellsX * kCellsY; ++c) fill[c] = cellStart[c];
                    for (unsigned n = 0; n < queued; ++n) {
                        const int cx = (queue[n].x + 16) >> 4, cy = (queue[n].y + 16) >> 4;
                        if (cx < 0 || cy < 0 || cx >= kCellsX || cy >= kCellsY) continue;
                        pts[fill[cy * kCellsX + cx]++] = {queue[n].x, queue[n].y, uint16_t(n), queue[n].depth, 0};
                    }
                }
                // Grupos de tiles que se sobrepoem (uniao por pares). Num grupo em que todos estao na mesma profundidade
                // comum (d < 4), desenhar na ordem do CPS-2 ja da o pixel certo (o mesmo argumento do caminho uniforme
                // acima): a posse pixel a pixel so e necessaria nos grupos com profundidades misturadas ou objetos 255.
                // (Um teste por tile, so com os vizinhos diretos, foi medido e mudou pixels na cena do fogo: o grupo fica.)
                static int16_t parent[kQueueCap];
                static uint8_t groupDepth[kQueueCap];
                auto find = [&](int i) { while (parent[i] != i) { parent[i] = parent[parent[i]]; i = parent[i]; } return i; };
                for (unsigned n = 0; n < queued; ++n) parent[n] = int16_t(n);
                for (int cy = 0; cy < kCellsY; ++cy) {
                    for (int cx = 0; cx < kCellsX; ++cx) {
                        const int c = cy * kCellsX + cx;
                        for (unsigned i = cellStart[c]; i < cellStart[c + 1]; ++i) {
                            const Pt o = pts[i];
                            int ro = -1; // (raiz do grupo de o: so muda quando outro grupo e pendurado nela)
                            for (int gy = cy - 1; gy <= cy + 1; ++gy) {
                                if (gy < 0 || gy >= kCellsY) continue;
                                for (int gx = cx - 1; gx <= cx + 1; ++gx) {
                                    if (gx < 0 || gx >= kCellsX) continue;
                                    const int c2 = gy * kCellsX + gx;
                                    for (unsigned j = cellStart[c2]; j < cellStart[c2 + 1]; ++j) {
                                        const Pt &m = pts[j];
                                        if (m.n <= o.n) continue; // (cada par uma vez)
                                        const int dx = m.x - o.x, dy = m.y - o.y;
                                        if (dx > -16 && dx < 16 && dy > -16 && dy < 16) {
                                            touches[o.n] = touches[m.n] = 1;
                                            if (ro < 0) ro = find(int(o.n));
                                            const int b = find(int(m.n));
                                            if (b != ro) parent[b] = int16_t(ro);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // profundidade do grupo: a comum a todos, ou 255 = misturada (ou com objeto 255 / irregular)
                for (unsigned n = 0; n < queued; ++n) groupDepth[n] = 254;
                for (unsigned n = 0; n < queued; ++n) {
                    if (!touches[n]) continue;
                    const int r = find(int(n));
                    const uint8_t d = queue[n].depth < 4 ? queue[n].depth : 255;
                    if (groupDepth[r] == 254) groupDepth[r] = d;
                    else if (groupDepth[r] != d) groupDepth[r] = 255;
                }
                for (unsigned n = 0; n < queued; ++n) {
                    if (!touches[n]) continue;
                    const int cx = (queue[n].x + 16) >> 4, cy = (queue[n].y + 16) >> 4;
                    if (cx < 0 || cy < 0 || cx >= kCellsX || cy >= kCellsY) continue; // (fora da grade: exato)
                    if (groupDepth[find(int(n))] < 4) touches[n] = 0; // grupo uniforme: a ordem de desenho resolve
                }
            }
            stats.ownTouchUs += get_ticks_us() - tPrep;
#ifndef DDSOM_CPU_OWNERSHIP // (-DDDSOM_CPU_OWNERSHIP: a posse so na CPU, como antes)
            // Posse pelo Z-buffer do RDP, em 4 faixas de 56 linhas (o Z-buffer de uma faixa ocupa o lugar de g_mask, que este
            // caminho nao usa). A posse do CPS-2: em cada pixel, o objeto de indice maior que tem pixel opaco ali e o dono,
            // mesmo escondido atras de um cenario. Passada 1: os tiles escrevem so o Z (profundidade fixa = ordem do objeto:
            // o maior indice fica mais perto). Passada 2: as camadas na ordem de sempre (sprites de cada profundidade e o
            // cenario seguinte); cada tile so desenha onde o Z e exatamente o dele.
            if (zAll) {
                constexpr int kBandH = 56;
                static_assert(sizeof g_mask >= size_t(kW) * kBandH * 2, "Z-buffer de uma faixa cabe em g_mask");
                data_cache_hit_writeback_invalidate(g_mask, sizeof g_mask); // (o RDP escreve ali: nada da CPU pode voltar por cima)
                const uint32_t zmem = PhysicalAddr(g_mask);
                auto zOf = [&](const Obj &o) { return uint16_t((1023u - o.obj) * 8u + 8u); }; // (multiplos de 8: exatos no formato do Z)
                g_priorityMark = 0;
                for (unsigned n = 0; n < queued; ++n) texOf[n] = nullptr; // (cada tile buscado uma vez: Refetch nas outras)
                // (os tiles de cada faixa, na ordem da fila, separados uma vez: as passadas nao percorrem a fila inteira)
                // (no espaco das linhas de posse, que este caminho nao usa: cada faixa com ate queued indices de 16 bits)
                uint16_t *bandList[4];
                for (int b = 0; b < 4; ++b) bandList[b] = owned + size_t(b) * queued;
                unsigned bandCount[4] = {};
                for (unsigned n = 0; n < queued; ++n) {
                    const Obj &o = queue[n];
                    for (int b = (o.y < 0 ? 0 : o.y) / kBandH; b < 4 && b * kBandH < o.y + 16; ++b)
                        bandList[b][bandCount[b]++] = uint16_t(n);
                }
                for (int b = 0; b < kH / kBandH; ++b) {
                    const int y0 = b * kBandH, y1 = y0 + kBandH;
                    ListFlush();
                    g_clipFrom = y0; g_clipTo = y1; g_bandFrom = y0; g_bandTo = y1;
                    const uint32_t zbase = zmem - uint32_t(kTop + y0) * kW * 2;
                    // limpa o Z da faixa (como imagem de cor de 16 bits)
                    rdpq_set_color_image_raw(0, zbase, FMT_RGBA16, kW, kTop + y1, kW * 2);
                    rdpq_set_scissor(0, kTop + y0, kW, kTop + y1);
                    rdpq_set_mode_fill(color_from_packed16(0xFFFC));
                    rdpq_fill_rectangle(0, kTop + y0, kW, kTop + y1);
                    rdpq_set_color_image(g_target);
                    rdpq_set_z_image_raw(0, zbase);
                    ResetGpuState(); // (modo normal, paletas e TMEM desconhecidas, corte na faixa)
                    // A lista da faixa e escrita uma vez, por profundidade (0..3, depois os que so reivindicam), cada grupo
                    // comecando com a sua profundidade fixa: a passada 1 envia tudo, a passada 2 cada grupo entre os cenarios.
                    unsigned grp[6] = {};
                    const bool reuse = g_list && g_rspTiles && g_listUsed + 2 * bandCount[b] + 8 <= kListCap;
                    if (reuse) {
                        ListFlush();
                        const unsigned order5[5] = {0, 1, 2, 3, 5};
                        for (unsigned gi = 0; gi < 5; ++gi) {
                            grp[gi] = g_listUsed;
                            int lastZ = -1;
                            for (unsigned k = 0; k < bandCount[b]; ++k) {
                                const unsigned n = bandList[b][k];
                                const Obj &o = queue[n];
                                if (o.depth != order5[gi]) continue;
                                const uint16_t zz = zOf(o);
                                if (zz != lastZ) { ListDepth(zz); lastZ = zz; }
                                const uint8_t *tex = texOf[n] = Refetch(g_pool16, o.at, texOf[n]);
                                BlitList(tex, 16, 16, 8, o.group, o.x, o.y, 16, 16, 0, 0, o.flipX, o.flipY);
                            }
                        }
                        grp[5] = g_listUsed;
                        g_listStart = g_listUsed; // (ja enviados abaixo: o ListFlush nao manda de novo)
#ifdef CPS2RECOMP_N64
                        data_cache_hit_writeback(g_list + grp[0] * 4, (grp[5] - grp[0]) * 16);
#endif
                    }
                    // passada 1: so o Z (a cor volta igual: memoria * 1)
                    rdpq_mode_blender(RDPQ_BLENDER((MEMORY_RGB, ZERO, MEMORY_RGB, ONE)));
                    rdpq_mode_zbuf(true, true);
                    rdpq_mode_zoverride(true, 0, 0);
                    if (reuse) {
                        ListSend(grp[0], grp[5] - grp[0]);
                    } else {
                        int lastZ = -1;
                        for (unsigned k = 0; k < bandCount[b]; ++k) {
                            const unsigned n = bandList[b][k];
                            const Obj &o = queue[n];
                            const uint16_t zz = zOf(o);
                            if (zz != lastZ) { ListDepth(zz); lastZ = zz; }
                            const uint8_t *tex = texOf[n] = Refetch(g_pool16, o.at, texOf[n]);
                            BlitList(tex, 16, 16, 8, o.group, o.x, o.y, 16, 16, 0, 0, o.flipX, o.flipY);
                        }
                        ListFlush();
                    }
                    // passada 2
                    for (unsigned depth = 0; depth < 4; ++depth) {
                        ResetGpuState();
                        rdpq_set_z_image_raw(0, zbase);
                        rdpq_mode_zbuf(true, false);
                        rdpq_mode_zmode(ZMODE_DECAL);
                        rdpq_mode_zoverride(true, 0, 0);
                        if (reuse) {
                            ListSend(grp[depth], grp[depth + 1] - grp[depth]);
                        } else {
                            int lastZ = -1;
                            for (unsigned k = 0; k < bandCount[b]; ++k) { // (so onde sao donos)
                                const unsigned n = bandList[b][k];
                                const Obj &o = queue[n];
                                if (o.depth != depth) continue;
                                const uint16_t zz = zOf(o);
                                if (zz != lastZ) { ListDepth(zz); lastZ = zz; }
                                const uint8_t *tex = texOf[n] = Refetch(g_pool16, o.at, texOf[n]);
                                BlitList(tex, 16, 16, 8, o.group, o.x, o.y, 16, 16, 0, 0, o.flipX, o.flipY);
                            }
                            ListFlush();
                        }
                        rdpq_mode_zbuf(false, false);
                        rdpq_mode_zmode(ZMODE_STANDARD);
                        rdpq_mode_zoverride(false, 0, 0);
                        if (depth < 3 && order[depth] && enabled(order[depth])) DrawPlane(v, int(order[depth]) - 1);
                    }
                }
                ListFlush();
                g_clipFrom = g_clipTo = 0; g_bandFrom = 0; g_bandTo = kH;
                ResetGpuState();
                stats.sceneUs += get_ticks_us() - t0;
                return;
            }
#endif
            // Resolve sprite ownership once. Ordinary priorities are then composed by RDP layer order;
            // only non-monotonic masks require background opacity tests on the CPU.
            for(unsigned n=queued;n>0;n--){
                Obj &o = queue[n - 1];
                auto *rows = owned + (n - 1) * 16;
                if (!touches[n - 1] && o.depth < 4) {
                    // sozinho e numa profundidade comum: desenha inteiro (pixel transparente nao muda nada) e as linhas
                    // de posse nao sao lidas (so os irregulares e coveredByNext, de quem encosta, as leem); o tile e
                    // buscado no desenho
                    texOf[n - 1] = nullptr;
                    o.ownership = Ownership::Full;
                    continue;
                }
                const uint8_t*tex=Fetch(g_pool16,o.at);
                texOf[n - 1] = tex;
                const uint16_t*bits=Opacity16(g_pool16,tex);
                int left=o.x<0?0:o.x,right=o.x+16>kW?kW:o.x+16;
                unsigned offset=left-o.x,limit=(1u<<(right-left))-1;
                const int firstRow = o.y < 0 ? -o.y : 0;
                const int endRow = o.y + 16 > kH ? kH - o.y : 16;
                if (!touches[n - 1]) { // sozinho: todo pixel opaco (dentro da tela) e dele
                    unsigned visibleBits = 0;
                    for (int dy = firstRow; dy < endRow; ++dy) {
                        unsigned opacity = bits[o.flipY ? 15 - dy : dy];
                        if (o.flipX) opacity = Reverse16(opacity);
                        opacity = (opacity >> offset) & limit;
                        rows[dy] = uint16_t(opacity << offset);
                        visibleBits |= opacity;
                    }
                    if (visibleBits) o.ownership = Ownership::Full;
                    continue;
                }
                // Linhas das mascaras zeradas so quando usadas pela primeira vez no quadro (zerar tudo custava ~2,5 ms:
                // ~40 KB de escrita com a cache de dados de 8 KB, cada linha indo ate a RDRAM)
                for (int dy = firstRow; dy < endRow; ++dy) {
                    const int y = o.y + dy;
                    if (g_rowGen[y] == g_rowGenNow) continue;
                    g_rowGen[y] = g_rowGenNow;
                    memset(g_mask[y], 0, sizeof g_mask[y]);
                }
                const unsigned wordIdx = unsigned(left) / 32;
                const unsigned shift = left & 31;
                const unsigned d = o.depth;
                unsigned visibleBits = 0, hiddenBits = 0, mustPunchBits = 0;
                auto resolveRows = [&]<bool crossesWord>() {
                    for (int dy = firstRow; dy < endRow; ++dy) {
                        const int y = o.y + dy;
                        unsigned opacity = bits[o.flipY ? 15 - dy : dy];
                        if (o.flipX) opacity = Reverse16(opacity);
                        opacity = (opacity >> offset) & limit;
                        MaskCell *cell = &g_mask[y][wordIdx];
                        const uint32_t cFirst = cell[0].c;
                        unsigned occupied = cFirst >> shift;
                        if constexpr (crossesWord) {
                            occupied |= cell[1].c << (32 - shift);
                        }
                        const unsigned hidden = opacity & occupied;
                        const unsigned visible = opacity & ~occupied;
                        rows[dy] = visible << offset;
                        visibleBits |= visible;
                        hiddenBits |= hidden;
                        if (hidden) {
                            if (d >= 4) {
                                mustPunchBits |= hidden;
                            } else {
                                unsigned val = cell[0].p[2] >> shift;
                                unsigned d0 = cell[0].p[0] >> shift;
                                unsigned d1 = cell[0].p[1] >> shift;
                                if constexpr (crossesWord) {
                                    const unsigned rem = 32 - shift;
                                    val |= cell[1].p[2] << rem;
                                    d0 |= cell[1].p[0] << rem;
                                    d1 |= cell[1].p[1] << rem;
                                }
                                unsigned uncovered = ~val;
                                if (d == 1) uncovered |= (~d1 & ~d0);
                                else if (d == 2) uncovered |= ~d1;
                                else if (d == 3) uncovered |= ~(d1 & d0);
                                mustPunchBits |= hidden & uncovered;
                            }
                        }
                        if (visible) {
                            const uint32_t loMask = visible << shift;
                            cell[0].c = cFirst | loMask;
                            if constexpr (crossesWord) {
                                cell[1].c |= visible >> (32 - shift);
                            }
                            if (d < 4) {
                                cell[0].p[2] |= loMask;
                                if (d & 1) cell[0].p[0] |= loMask;
                                if (d & 2) cell[0].p[1] |= loMask;
                                if constexpr (crossesWord) {
                                    const uint32_t hiMask = visible >> (32 - shift);
                                    cell[1].p[2] |= hiMask;
                                    if (d & 1) cell[1].p[0] |= hiMask;
                                    if (d & 2) cell[1].p[1] |= hiMask;
                                }
                            }
                        }
                    }
                };
                if (shift + (right - left) > 32) resolveRows.template operator()<true>();
                else resolveRows.template operator()<false>();
                if (visibleBits) {
                    o.ownership = hiddenBits ? (mustPunchBits ? Ownership::Partial : Ownership::Covered) : Ownership::Full;
                }
            }
            if (needBgMask) {
                // Os cenarios so gravam a mascara de fundo nas celulas 8x8 marcadas em g_spriteCells (Blit), e so os
                // sprites irregulares a leem, nas linhas deles (que estao nessas celulas): zera so essas faixas.
                for (int gy = 0; gy < kH / 8; ++gy) {
                    const uint8_t *cells = &g_spriteCells[gy * (kW / 8)];
                    bool any = false;
                    for (int gx = 0; gx < kW / 8; ++gx) if (cells[gx]) { any = true; break; }
                    if (!any) continue;
                    for (int y = gy * 8; y < gy * 8 + 8; ++y) for (auto &m : g_mask[y]) m.p[0] = m.p[1] = m.p[2] = 0;
                }
            }
            const uint32_t tOwned = get_ticks_us();
            stats.ownerUs += tOwned - tQueued;
            unsigned packet=0;
            // The next sprite may cover the hidden pixels when both draw at the same depth.
            // Test its owned rows, since opacity alone can include pixels claimed at another depth.
            auto coveredByNext = [&](unsigned index, const uint8_t *tex) {
                if (index + 1 == queued) return false;
                const Obj &o = queue[index];
                const Obj &next = queue[index + 1];
                const int dx = next.x - o.x;
                const int dy = next.y - o.y;
                if (next.depth != o.depth || next.ownership == Ownership::Hidden ||
                    dx <= -16 || dx >= 16 || dy <= -16 || dy >= 16)
                    return false;
                const auto *rows = owned + index * 16;
                const auto *nextRows = rows + 16;
                const auto *opacity = Opacity16(g_pool16, tex);
                const int left = o.x < 0 ? -o.x : 0;
                const int right = o.x + 16 > kW ? kW - o.x : 16;
                const unsigned clip = ((1u << right) - 1) & ~((1u << left) - 1);
                for (int y = 0; y < 16; ++y) {
                    if (o.y + y < 0 || o.y + y >= kH) continue;
                    unsigned opaque = opacity[o.flipY ? 15 - y : y];
                    if (o.flipX) opaque = Reverse16(opaque);
                    const unsigned hidden = opaque & clip & ~rows[y];
                    if (!hidden) continue;
                    const int nextY = y - dy;
                    if (nextY < 0 || nextY >= 16) return false;
                    const unsigned coverage = dx >= 0 ? unsigned(nextRows[nextY]) << dx
                                                      : unsigned(nextRows[nextY]) >> -dx;
                    if (hidden & ~coverage) return false;
                }
                return true;
            };
            auto draw=[&](unsigned index,bool irregular){
                const Obj &o = queue[index];
                if (o.mask == 255 || o.ownership == Ownership::Hidden) return;
                const uint8_t *tex = Refetch(g_pool16, o.at, texOf[index]);
                if (!irregular && (o.ownership == Ownership::Full || o.ownership == Ownership::Covered || coveredByNext(index, tex))) {
                    BlitList(tex,16,16,8,o.group,o.x,o.y,16,16,0,0,o.flipX,o.flipY);
                    ++stats.objects;
                    return;
                }
                const uint16_t *rows = owned + index * 16;
                if(packet==kResolvedSlots){FlushCaches();packet=0;}
                auto*out=g_resolved[packet];memset(out,255,128);bool any=false;
                bool unchanged = o.ownership == Ownership::Full;
                const int left = o.x < 0 ? 0 : o.x;
                const unsigned offset = left - o.x;
                for(int dy=0;dy<16;dy++){
                    int y=o.y+dy;if(y<0||y>=kH)continue;
                    auto*src=tex+(o.flipY?15-dy:dy)*8;
                    unsigned visible=rows[dy]>>offset;
                    if(irregular){
                        const unsigned hidden = BackgroundHidden(o.mask, RowBits(PriorityRow(0, y), left),
                            RowBits(PriorityRow(1, y), left), RowBits(PriorityRow(2, y), left));
                        if (visible & hidden) unchanged = false;
                        visible &= ~hidden;
                    }
                    if(!visible)continue;
                    ResolvedRow(out+dy*8,src,visible<<offset,o.flipX);any=true;
                }
                stats.objects++;
                if(!any)return;
                if (unchanged) {
                    BlitList(tex,16,16,8,o.group,o.x,o.y,16,16,0,0,o.flipX,o.flipY);
                } else {
                    data_cache_hit_writeback(out,128);
                    BlitList(out,16,16,8,o.group,o.x,o.y,16,16,0,0,false,false);
                    ++packet;
                    ++stats.resolved;
                }
            };
            const uint32_t bg0 = stats.backgroundUs;
            for(unsigned depth=0;depth<4;depth++){
                g_priorityMark=0;
                for(unsigned n=0;n<queued;n++)if(queue[n].depth == depth)draw(n,false);
                if(depth<3&&order[depth]&&enabled(order[depth])){g_priorityMark=needBgMask?1u<<depth:0;DrawPlane(v,int(order[depth])-1);}
            }
            g_priorityMark=0;
            for(unsigned n=queued;n>0;n--)if(queue[n-1].depth == 4)draw(n-1,true);
            {const uint32_t t=get_ticks_us();stats.spriteUs+=(t-tOwned)-(stats.backgroundUs-bg0);stats.sceneUs+=t-t0;}
            return;
        }
        if (needBgMask) for (auto &row : g_mask) for (auto &m : row) m.p[0] = m.p[1] = m.p[2] = 0;
        // Draw the backgrounds and retain their opacity/priority only where sprites can touch them.
        for(int n=0;n<3;n++)if(order[n]&&enabled(order[n])){
            g_priorityMark=1u<<n;DrawPlane(v,int(order[n])-1);
        }
        g_priorityMark=0;
        // CPS-2 sprite ownership is independent of background priority: later objects claim first,
        // even when their own pixel is hidden behind a background layer.
        unsigned packet=0;
        for(unsigned n=queued;n>0;n--){
            const Obj&o=queue[n-1];stats.objects++;if(Empty(o.at,128,-1))continue;
            const uint8_t*tex=Fetch(g_pool16,o.at);
            const uint16_t *opacity = Opacity16(g_pool16, tex);
            if(packet==kResolvedSlots){FlushCaches();packet=0;}
            uint8_t*out=g_resolved[packet];memset(out,255,128);bool any=false,unchanged=true;
            int left=o.x<0?0:o.x,right=o.x+16>kW?kW:o.x+16;
            unsigned offset=left-o.x,limit=(1u<<(right-left))-1;
            for(int dy=0;dy<16;dy++){
                int y=o.y+dy;if(y<0||y>=kH)continue;
                const int row = o.flipY ? 15 - dy : dy;
                const uint8_t *src = tex + row * 8;
                unsigned opaque = opacity[row];
                if (o.flipX) opaque = Reverse16(opaque);
                opaque=(opaque>>offset)&limit;
                unsigned visible=opaque&~RowBits(ClaimRow(y),left);
                Claim(ClaimRow(y),left,opaque);
                if(visible!=opaque)unchanged=false;
                if(!visible)continue;
                if(!ddsom::g_options.videoFastPaths||o.mask){
                    if(ddsom::g_options.videoFastPaths&&o.mask==255){unchanged=false;continue;}
                    const unsigned hidden = BackgroundHidden(o.mask, RowBits(PriorityRow(0, y), left),
                        RowBits(PriorityRow(1, y), left), RowBits(PriorityRow(2, y), left));
                    if(visible&hidden)unchanged=false;
                    visible&=~hidden;if(!visible)continue;
                }
                ResolvedRow(out+dy*8,src,visible<<offset,o.flipX);any=true;
            }
            if(any){
                if(ddsom::g_options.videoFastPaths&&unchanged&&o.mask==0)BlitList(tex,16,16,8,o.group,o.x,o.y,16,16,0,0,o.flipX,o.flipY);
                else{data_cache_hit_writeback(out,128);BlitList(out,16,16,8,o.group,o.x,o.y,16,16,0,0,false,false);packet++;}
            }
        }
        stats.sceneUs += get_ticks_us() - t0;
    }
};

void RdpVideoInit(uint32_t gfxPi, size_t gfxSize, const uint8_t *empty) {
    g_gfxPi = gfxPi;
    g_gfxSize = gfxSize;
    g_empty = empty;
    g_pool8.Init(64, 512);
    N64Video::ImageInit();
    g_pool16.Init(128, 1024); // (na entrada dos 6 herois os tiles de sprite nao cabiam em 512 e eram relidos todo quadro)
    g_poolMap.Init(128, 512);
    // Only one plane uses 32x32 tiles. At most 13 by 8 tiles intersect the viewport.
    g_pool32.Init(512, 128);
    g_tlut = static_cast<uint16_t *>(memalign(16, 0xC00 * 2)); // (escrito pela CPU: writeback antes do RDP)
#ifdef CPS2RECOMP_N64
    g_list = static_cast<uint32_t *>(memalign(16, kListCap * 16));
    g_tilesOvl = rspq_overlay_register(&rsp_tiles);
#endif
}

// (medicao: onde ficaram as estruturas do desenho alocadas no heap, para o mapa de conflitos do cache de dados)
void RdpVideoLayout() {
    auto pool = [](const char *n, const Pool &p) {
        debugf("[LAYOUT] %s.data %08lx %lu\n", n, (unsigned long)(uintptr_t)p.data, (unsigned long)(p.bytes * p.count));
        debugf("[LAYOUT] %s.tag %08lx %lu\n", n, (unsigned long)(uintptr_t)p.tag, (unsigned long)(p.count * 4));
        debugf("[LAYOUT] %s.used %08lx %lu\n", n, (unsigned long)(uintptr_t)p.used, (unsigned long)(p.count * 4));
        debugf("[LAYOUT] %s.lookup %08lx %lu\n", n, (unsigned long)(uintptr_t)p.lookup, (unsigned long)((p.mask + 1) * 4));
        if (p.opacity) debugf("[LAYOUT] %s.opacity %08lx %lu\n", n, (unsigned long)(uintptr_t)p.opacity, (unsigned long)(p.count * 32));
    };
    pool("pool8", g_pool8); pool("pool16", g_pool16); pool("pool32", g_pool32);
    debugf("[LAYOUT] g_list %08lx %lu\n", (unsigned long)(uintptr_t)g_list, (unsigned long)(kListCap * 16));
    debugf("[LAYOUT] g_tlut %08lx %lu\n", (unsigned long)(uintptr_t)g_tlut, (unsigned long)(0xC00 * 2));
}

void RdpVideoSetRspTiles(bool on) {
    g_rspTiles = on;
}

void RdpVideoSetTest(bool tlutMap, bool tmemCache) {
    g_tlutMap = tlutMap;
    g_tmemCache = tmemCache;
}

void RdpVideoSetHide(bool sprites, bool planes) {
    g_hideSprites = sprites;
    g_hidePlanes = planes;
}

void RdpVideoDraw(NativeBoard &video, Stats &stats, void*target) {
    g_target=static_cast<surface_t*>(target);
    N64Video::Draw(video, stats);
    static uint32_t frames = 0;
    ListFlush(); // (o resto da lista do quadro, antes do texto do painel e do fim do quadro)
    if ((++frames & 511) == 0) {
        debugf("[CENARIOS] tiles=%lu copias=%lu quadros_com_posse=%lu\n", (unsigned long)N64Video::g_imageTiles,
               (unsigned long)N64Video::g_imageCopies, (unsigned long)N64Video::g_ownershipFrames);
        N64Video::g_imageTiles = N64Video::g_imageCopies = N64Video::g_ownershipFrames = 0;
    }
}

} // namespace cps2recomp


