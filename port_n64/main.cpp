#include <cstring>
#include <malloc.h>
#include <new>
// Shadow over Mystara para Nintendo 64: o port nativo.
// O codigo do jogo (o programa do 68000, traduzido para MIPS) roda sobre a placa nativa (board.cpp): memoria e
// registradores como dados, o vblank uma vez por frame e o frame encerrado quando o agendador do jogo fica ocioso.
// Static MIPS recompilation retains the 68000 register/cycle representation. A imagem e desenhada pelo RDP
// (rdp_video.cpp) a partir dos mapas de tiles, da lista de objetos e da paleta que o jogo montou.
// Os ROMs ficam no cartucho: o programa lido por um cache de paginas (rom_cache.cpp), os graficos em CI4 por DMA.
// Tela 384x240 (a do CPS-2, 384x224, com 8 linhas em cima e embaixo).
// Os comandos de som acionam WAV64 no mixer do RSP.
// Telemetria [DD_SOM_PERF] no log a cada 60 frames (run_ares.ps1 grava em telemetria.log).
#include <libdragon.h>

#include "audio.h"
#include "save.h"
#include "run_options.h"
#ifndef DDSOM_PROFILE
#define DDSOM_PROFILE 0
#endif
#ifndef DDSOM_BENCH_FRAMES
#define DDSOM_BENCH_FRAMES 0
#endif
// Log por ISViewer/USB: so nos builds de medicao. Na ROM de jogar fica desligado (num flashcart sem PC o USB
// atrasa ou trava o jogo) e nada de texto aparece na tela.
#ifndef DDSOM_LOG
#define DDSOM_LOG (DDSOM_BENCH_FRAMES > 0)
#endif
// Painel de tempos na tela, para medir no console sem USB (e botoes que escondem camadas).
#ifndef DDSOM_HUD
#define DDSOM_HUD 0
#endif
#include "board.h"
#include "bench_gameplay.h"
#include "cold_n64.h"
#include "cart_n64.h"
#include "perf_n64.h"
#include "rdp_video.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace cps2recomp;

namespace cps2recomp {
void RomCacheReport();
void RomCacheInit(RomCache &c, uint32_t pi, uint32_t size, unsigned slots = RomCache::kSlots); // (rom_cache.cpp)
void RegisterGame();                                       // (runtime/no_game.cpp)
}

namespace {
    struct CartFile {
        uint32_t pi = 0;
        uint32_t size = 0;
        const uint8_t *p = nullptr; // (KSEG1: o N64 nao aceita cache no cartucho)
    };

    CartFile Cart(const char *name) {
        CartFile out;
        const uint32_t addr = dfs_rom_addr(name);
        if (!addr) {
            debugf("arquivo ausente no cartucho: %s\n", name);
            return out;
        }
        FILE *f = fopen((std::string("rom:/") + name).c_str(), "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            out.size = static_cast<uint32_t>(ftell(f));
            fclose(f);
        }
        out.pi = addr;
        out.p = reinterpret_cast<const uint8_t *>(0xA0000000u | addr);
        return out;
    }

    std::vector<uint8_t> Load(const char *name) {
        std::vector<uint8_t> v;
        FILE *f = fopen((std::string("rom:/") + name).c_str(), "rb");
        if (!f) {
            return v;
        }
        fseek(f, 0, SEEK_END);
        v.resize(ftell(f));
        fseek(f, 0, SEEK_SET);
        fread(v.data(), 1, v.size(), f);
        fclose(f);
        return v;
    }

    uint16_t Pad(const joypad_buttons_t &b, const joypad_inputs_t &in) {
        uint16_t out = 0;
        if (b.d_right || in.stick_x > 40) out |= kPadRight;
        if (b.d_left || in.stick_x < -40) out |= kPadLeft;
        if (b.d_down || in.stick_y < -40) out |= kPadDown;
        if (b.d_up || in.stick_y > 40) out |= kPadUp;
        if (b.b) out |= kPadB1;       // Attack
        if (b.a) out |= kPadB2;       // Jump
        if (b.c_right) out |= kPadB3; // Select
        if (b.c_down) out |= kPadB4;  // Use
        if (b.start) out |= kPadStart;
        if (b.z) out |= kPadCoin;
        return out;
    }

    void Status(const char *text) {
        surface_t *fb = display_get();
        graphics_fill_screen(fb, 0);
#if DDSOM_LOG || DDSOM_HUD
        graphics_draw_text(fb, 16, 16, "Shadow over Mystara N64");
        graphics_draw_text(fb, 16, 32, text);
#endif
        display_show(fb);

        fprintf(stderr, "%s\n", text);
    }

    volatile uint32_t g_vblanks = 0;
    void OnVblank() {
        g_vblanks++;
    }

    // RDP em paralelo com a CPU: o quadro vai para o RDP sem esperar; quando ele termina, este callback (na
    // interrupcao) entrega o quadro a tela. A CPU segue com a logica do quadro seguinte enquanto o RDP desenha.
    // No console o RDP leva varios ms por quadro (no Ares quase nada): esperado em serie, isso se somava a CPU.
#if DDSOM_BENCH_FRAMES
    // Perfil por amostragem do codigo MIPS (so na medicao): um timer a ~10 kHz anota onde a CPU estava (EPC da
    // interrupcao), em faixas de 64 bytes; no fim, as faixas mais cheias vao para o log (enderecos -> funcoes no PC).
    constexpr unsigned kSampleSlots = 4096;
    uint32_t g_sampleKey[kSampleSlots], g_sampleCount[kSampleSlots], g_sampleLost = 0, g_sampleTotal = 0;
    volatile bool g_sampling = false;
    void SampleTimer(int) {
        if (!g_sampling) return;
        const uint32_t pc = uint32_t(C0_EPC());
        const uint32_t key = (pc >> 6) | 1u;
        unsigned at = (key * 2654435761u) >> 20;
        for (unsigned n = 0; n < 16; n++, at = (at + 1) & (kSampleSlots - 1)) {
            if (g_sampleKey[at] == key) { g_sampleCount[at]++; g_sampleTotal++; return; }
            if (!g_sampleKey[at]) { g_sampleKey[at] = key; g_sampleCount[at] = 1; g_sampleTotal++; return; }
        }
        g_sampleLost++;
    }
    void SampleReport() {
        debugf("[DDSOM_SAMPLES] total=%lu lost=%lu\n", (unsigned long)g_sampleTotal, (unsigned long)g_sampleLost);
        for (unsigned k = 0; k < 400; k++) {
            unsigned best = kSampleSlots;
            for (unsigned n = 0; n < kSampleSlots; n++)
                if (g_sampleCount[n] && (best == kSampleSlots || g_sampleCount[n] > g_sampleCount[best])) best = n;
            if (best == kSampleSlots) break;
            debugf("[DDSOM_SAMPLE] addr=%08lx count=%lu\n", (unsigned long)((g_sampleKey[best] & ~1u) << 6), (unsigned long)g_sampleCount[best]);
            g_sampleCount[best] = 0;
        }
    }
#endif
    volatile uint32_t g_gpuStart = 0, g_gpuTicks = 0, g_gpuFrames = 0;
    void FrameDone(void *fb) {
        g_gpuTicks += TICKS_READ() - g_gpuStart;
        g_gpuFrames++;
        display_show(static_cast<surface_t *>(fb));
    }
} // namespace

#if DDSOM_BENCH_FRAMES
static bool g_layoutPending = false;
namespace cps2recomp { void RdpVideoLayout(); }
#endif
int main() {
    // A pilha comeca no topo da RAM (posto pelo boot) e a parte quente dela fica de ~0 a 1,7 KB abaixo deste quadro do
    // main; sem nada feito, caia nos mesmos indices do cache de dados que g_pool16, g_romData e os registradores do 68000,
    // e eles se expulsavam a cada acesso. Reservar aqui o tamanho certo leva essa parte para a faixa dela no layout fixo
    // (runtime/cart_n64.h; medido no ares-64, tools/dcache_map.py mostra o mapa)
    {
        volatile uint8_t top = 0;
        const uint32_t now = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&top)) & 0x1FF0u;
        // (a pilha das funcoes chamadas comeca ~0x120 bytes abaixo desta variavel: o resto do quadro do main; medido)
        const uint32_t want = (cps2recomp::SmallDataIndex() + cps2recomp::kHotStackEnd + 0x120u) & 0x1FF0u;
        const uint32_t shift = (now - want) & 0x1FF0u;
        volatile uint8_t *stackShift = static_cast<volatile uint8_t *>(__builtin_alloca(shift + 16));
        stackShift[0] = top;
    }
    ddsom::g_options.audio=DDSOM_PROFILE==1?ddsom::AudioMode::NativeDriver:DDSOM_PROFILE==2?ddsom::AudioMode::Silent:ddsom::AudioMode::Recorded;
    ddsom::g_options.accurateVideo=DDSOM_PROFILE!=4;
    ddsom::g_options.videoFastPaths=DDSOM_PROFILE==0||DDSOM_PROFILE>=5;
#ifdef DDSOM_EXACT_VIDEO // (medicao: o desenhista exato de referencia, sem os atalhos de posse)
    ddsom::g_options.videoFastPaths=false;
#endif
    ddsom::g_options.save=DDSOM_PROFILE==0||DDSOM_PROFILE==7;
    g_profileNative=false; // (ligado so na janela do amostrador, abaixo)
#if DDSOM_LOG
    debug_init_isviewer();
    debug_init_usblog();
#endif
    dfs_init(DFS_DEFAULT_LOCATION);
    // (antes do display: as vagas do codigo frio ficam num endereco fixo no topo da RAM, para o qual os grupos foram ligados)
    cps2recomp::cold::Init();
    resolution_t res = {};
    res.width = 384;
    res.height = 240;
    res.interlaced = INTERLACE_OFF;
    res.aspect_ratio = 4.0f / 3.0f;
    res.overscan_margin = 0;
    display_init(res, DEPTH_16_BPP, 2, GAMMA_NONE, FILTERS_RESAMPLE);
    rdpq_init();
    if constexpr (DDSOM_PROFILE == 9) rdpq_debug_start();
    joypad_init();
    register_VI_handler(OnVblank);
    debugf("[DDSOM_BUILD_PROFILE] profile=%d benchmark_frames=%d\n",DDSOM_PROFILE,DDSOM_BENCH_FRAMES);
    Status("iniciando");

    const CartFile program = Cart("program.bin"), opcodes = Cart("opcodes.bin"), gfx = Cart("gfx.bin");
    static std::vector<uint8_t> empty = Load("empty.bin");
    assertf(program.pi && opcodes.pi && gfx.pi && empty.size() >= (gfx.size + 255) / 256,
            "Missing or truncated cartridge resources");
    RomCacheInit(g_romData, program.pi, program.size);
    // (128 paginas = 64 KB: com 32 o cache de opcodes buscava ~8 paginas por quadro no cartucho em combate, ~1,2 ms
    // de espera de DMA por quadro; a RAM veio do deposito de tiles 16x16, que quase nao errava com 1024)
    RomCacheInit(g_romOpcodes, opcodes.pi, opcodes.size, 128);
    RdpVideoInit(gfx.pi, gfx.size, empty.data());

    ddsom::AudioInit();
    RegisterGame();
    // Cache de dados do VR4300 (8 KB, mapeamento direto: indice = endereco & 0x1FF0). A placa e alocada de modo que os
    // registradores do 68000 (board->cpu, o dado mais usado do programa) caiam na faixa deles no layout fixo
    // (runtime/cart_n64.h), em vez de onde a ordem das alocacoes os puser (antes caiam na faixa da pilha e as duas se
    // expulsavam; medido com o histograma de recargas do ares-64)
    static NativeBoard *board = new (static_cast<uint8_t *>(cps2recomp::HotPlace(uint32_t(sizeof(NativeBoard)), 0)) +
        ((cps2recomp::SmallDataIndex() + cps2recomp::kHotCpuIndex - offsetof(NativeBoard, cpu)) & 0x1FF0u)) NativeBoard();
#if DDSOM_BENCH_FRAMES // (medicao: enderecos do heap e da pilha para o mapa de conflitos do cache de dados)
    {
        auto at = [](const char *n, const void *p, size_t sz) { debugf("[LAYOUT] %s %08lx %lu\n", n, (unsigned long)(uintptr_t)p, (unsigned long)sz); };
        at("board", board, sizeof *board); at("board.cpu", &board->cpu, sizeof board->cpu); at("board.ram", board->ram, sizeof board->ram);
        at("board.videoRam", board->videoRam, sizeof board->videoRam); at("board.objectRam", board->objectRam, sizeof board->objectRam);
        at("romData.data", cps2recomp::g_romData.data, 65536); at("romOpcodes.data", cps2recomp::g_romOpcodes.data, 65536);
        at("romSamples.data", cps2recomp::g_romSamples.data, 65536);
        at("hotArena", cps2recomp::HotArena(), cps2recomp::kHotArenaBytes);
        int local; at("stack", &local, 4);
        g_layoutPending = true;
    }
#endif
    board->program = program.p;
    board->opcodes = opcodes.p;
    board->programSize = program.size;
    board->Reset();
    board->optimizePolling=DDSOM_PROFILE==0||DDSOM_PROFILE>=6;
#ifdef DDSOM_BOARD_SNAP
    // (medicao: comeca de um retrato da placa tirado de um savestate do ares-64 na mesma versao do port, em rom:/board_snap.bin,
    //  copiado durante o desenho de um quadro; mesma estrutura NativeBoard, entao os campos sao copiados pelo offsetof deste
    //  build. So o estado do jogo: ponteiros, caches e o motor de som ficam como o Reset os deixou)
    {
        FILE *f = fopen("rom:/board_snap.bin", "rb");
        assertf(f, "board_snap.bin ausente");
        // (lido campo a campo direto do arquivo: o heap nao tem 300 KB livres)
        NativeBoard &b = *board;
        auto rd = [&](void *dst, size_t off, size_t n) { fseek(f, long(off), SEEK_SET); assertf(fread(dst, 1, n, f) == n, "board_snap.bin curto"); };
#define SNAP(field) rd(&b.field, offsetof(NativeBoard, field), sizeof b.field)
        SNAP(ram); SNAP(videoRam); SNAP(objectRam); SNAP(extraRam); SNAP(soundRam); SNAP(cpsA); SNAP(cpsB); SNAP(objectRegs);
        SNAP(objectBank); SNAP(objects); SNAP(lastObject); SNAP(priorityControl); SNAP(palette);
        SNAP(schedulerPassSeen); SNAP(schedulerWorked); SNAP(passRun); SNAP(passState); SNAP(passWrites); SNAP(passHashNow);
        rd(b.eeprom.words, offsetof(NativeBoard, eeprom) + offsetof(Eeprom, words), sizeof b.eeprom.words);
#undef SNAP
        b.paletteChanged = true; b.palettePagesChanged = 0x3F;
        b.pollValid = false;
        alignas(16) static uint8_t cpuRaw[sizeof(M68K)];
        rd(cpuRaw, offsetof(NativeBoard, cpu), sizeof cpuRaw);
        fclose(f);
        const auto &s = *reinterpret_cast<const NativeBoard *>(cpuRaw - offsetof(NativeBoard, cpu));
        M68K &c = b.cpu; const M68K &o = s.cpu;
        memcpy(c.d, o.d, sizeof c.d); memcpy(c.a, o.a, sizeof c.a);
        c.otherSP = o.otherSP; c.writeHash = o.writeHash; c.pc = o.pc;
        c.flagC = o.flagC; c.flagV = o.flagV; c.flagZ = o.flagZ; c.flagN = o.flagN; c.flagX = o.flagX;
        c.supervisor = o.supervisor; c.trace = o.trace; c.interruptMask = o.interruptMask; c.stopped = o.stopped;
        c.cycles = o.cycles; c.budget = o.budget;
        c.waitCycles = o.waitCycles; c.waitResume = o.waitResume; c.waitStack = o.waitStack; c.waitClears = o.waitClears; c.waitArmed = o.waitArmed;
        c.SetInterruptLevel(o.InterruptLevel());
        c.objWrite = b.objectRam[b.objectBank ^ 1];
        debugf("[SNAP] placa carregada: pc=%06lx ciclos=%llu\n", (unsigned long)c.pc, (unsigned long long)c.cycles);
        { heap_stats_t hs; sys_get_heap_stats(&hs); debugf("[SNAP] heap livre=%d usado=%d total=%d\n", hs.free, hs.used, hs.total); }
    }
#endif
    Status("rodando");
    rdpq_text_register_font(FONT_BUILTIN_DEBUG_MONO, rdpq_font_load_builtin(FONT_BUILTIN_DEBUG_MONO));

    if(ddsom::g_options.save)ddsom::SaveInit(*board);

    uint32_t nextLogic=get_ticks_us(),logicFrames=0,winLogic=0,skipped=0,maxLogic=0,maxScene=0;
    uint64_t sumAudio=0,sumAcquire=0,sumSave=0,pureLogic=0,pureScene=0;
    uint32_t overruns=0,presented=0;uint64_t resyncUs=0;
    uint32_t maxDebt=0;
    constexpr uint32_t logicPeriod=16768; // 512*262 / 8 MHz, the reference board's exact frame period.
    uint32_t frames = 0, vblank0 = g_vblanks, winFrames = 0, winStart = get_ticks_us();
    uint64_t sumLogic = 0, sumScene = 0, sumWait = 0;
    uint32_t sumRects = 0, sumMisses = 0, sumUploads = 0;
    char shown[64] = "";
    unsigned cacheWaits = 0, cacheWaitUs = 0, descriptors = 0, backgroundUs = 0;
    uint32_t phQueue = 0, phOwner = 0, phSprite = 0, phQueued = 0, phResolved = 0, phDrawn = 0, phPrep = 0, phTouch = 0, phBlitCache = 0, phPlaneTiles = 0;
    unsigned minHeap = UINT32_MAX, maxOwnership = 0, ownershipFallbacks = 0;
#ifdef DDSOM_DRAW_ALL // (medicao A/B: todo quadro desenhado, para as duas versoes fazerem exatamente o mesmo trabalho)
    bool skipDrawEnabled = false;
#else
    bool skipDrawEnabled = true;
#endif
    bool tlutMap = true, tmemCache = DDSOM_PROFILE!=8;

    for (;;) {
        joypad_poll();
        { // L: liga/desliga o salto de desenho (comparar fluidez da imagem com a velocidade do jogo)
            static bool lastL = false;
            const bool l = joypad_get_buttons(JOYPAD_PORT_1).l;
            if (l && !lastL) skipDrawEnabled = !skipDrawEnabled;
            lastL = l;
        }
#if DDSOM_HUD
        { // R esconde os sprites, C-cima esconde os cenarios: mede o custo de cada parte no console
            static bool lastR = false, lastCu = false, lastCl = false, hideSprites = false, hidePlanes = false, rspTiles = true;
            const joypad_buttons_t b = joypad_get_buttons(JOYPAD_PORT_1);
            if (b.r && !lastR) hideSprites = !hideSprites;
            if (b.c_up && !lastCu) hidePlanes = !hidePlanes;
            if (b.c_left && !lastCl) rspTiles = !rspTiles; // C-esquerda: cenarios pelo RSP ou pelo caminho antigo
            lastR = b.r; lastCu = b.c_up; lastCl = b.c_left;
            RdpVideoSetHide(hideSprites, hidePlanes);
            RdpVideoSetRspTiles(rspTiles);
        }
#endif
        for (int p = 0; p < 4; p++) {
            const joypad_port_t port = static_cast<joypad_port_t>(p);
            uint16_t benchPad = 0;
            if (p == 0) {
                if constexpr (DDSOM_PROFILE == 13) benchPad = ddsom::FirstGameplayPad(frames);
                if constexpr (DDSOM_PROFILE == 12) {
                    benchPad = ((frames % 300) == 180 ? kPadCoin : 0) |
                               ((frames % 300) == 240 ? kPadStart : 0) |
                               (frames > 60 ? kPadRight : 0) |
                               ((frames % 20) < 5 ? kPadB1 : 0);
                }
            }
            board->players[p] = DDSOM_BENCH_FRAMES ? benchPad : Pad(joypad_get_buttons(port), joypad_get_inputs(port));
        }

        RdpVideoSetTest(tlutMap,tmemCache);
        if(!DDSOM_BENCH_FRAMES){static uint16_t last=0;if(board->players[0]!=last){last=board->players[0];debugf("[DDSOM_INPUT] p1=%04x\n",unsigned(last));}}
        while(int32_t(get_ticks_us()-nextLogic)<0)ddsom::AudioPoll();
        const uint32_t iterStart = get_ticks_us();
        {
            uint64_t audioBefore=ddsom::AudioTimeTicks();
            uint32_t t0=get_ticks_us();board->RunFrame();uint32_t dt=get_ticks_us()-t0;
#ifdef DDSOM_STATE_HASH // (verificacao do tradutor: o estado inteiro do jogo a cada quadro de logica, para comparar dois builds)
            {
                uint32_t h = 2166136261u;
                auto mix = [&](const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i += 4) { uint32_t w; memcpy(&w, p + i, 4); h = (h ^ w) * 16777619u; } };
                mix(board->ram, sizeof board->ram); mix(board->videoRam, sizeof board->videoRam); mix(&board->objectRam[0][0], sizeof board->objectRam);
                for (int r = 0; r < 8; r++) { h = (h ^ board->cpu.d[r]) * 16777619u; h = (h ^ board->cpu.a[r]) * 16777619u; }
                h = (h ^ board->cpu.pc) * 16777619u;
                debugf("[STATE] f=%lu h=%08lx\n", (unsigned long)frames, (unsigned long)h);
            }
#endif
#ifdef DDSOM_BOARD_SNAP
            if ((frames % 120) == 0) { heap_stats_t hs; sys_get_heap_stats(&hs); debugf("[SNAP] f=%lu heap livre=%d\n", (unsigned long)frames, hs.free); }
#endif
            uint32_t audioInside=TICKS_TO_US(ddsom::AudioTimeTicks()-audioBefore);pureLogic+=dt>audioInside?dt-audioInside:0;
            sumLogic+=dt;if(dt>maxLogic)maxLogic=dt;logicFrames++;winLogic++;nextLogic+=logicPeriod;
            uint8_t request[16];t0=get_ticks_us();
            while(board->PopSound(request))ddsom::AudioRequest(request);
            ddsom::AudioPoll();sumAudio+=get_ticks_us()-t0;
        }
        uint32_t now=get_ticks_us();
        if(int32_t(now-nextLogic)>0&&now-nextLogic>maxDebt)maxDebt=now-nextLogic;
        // Skip drawing when a small logic backlog can be recovered; never discard game updates.
        // Exactly one simulated frame per presentation; never batch four expensive updates.
        // Atrasado em relacao ao relogio de 60 Hz da placa: este quadro nao e desenhado (a logica ja rodou, nada se perde).
        // Nunca dois quadros seguidos sem desenho: a imagem fica em pelo menos 30 quadros por segundo.
        static bool lastDrawSkipped = false;
        static uint32_t lastIterUs = 0;
        bool forceDraw = false;
#ifdef DDSOM_FB_DUMP
        { static const uint32_t kShots[] = {DDSOM_FB_DUMP}; for (uint32_t shot : kShots) if (frames == shot) forceDraw = true; }
#endif
        const bool skipDraw = !forceDraw && skipDrawEnabled && !lastDrawSkipped && (int32_t(now-nextLogic)>0 || lastIterUs>logicPeriod);
        lastDrawSkipped = skipDraw;
        uint32_t iterAcquireUs = 0;
        if(skipDraw){skipped++;}
        else{
        uint32_t acquire=get_ticks_us();
        // Buffer livre = o quadro anterior ja foi para a tela (logo o RDP dele terminou). Enquanto espera, o som anda.
        surface_t *fb;
        while ((fb = display_try_get()) == nullptr) ddsom::AudioPoll();
        iterAcquireUs=get_ticks_us()-acquire;
        sumAcquire+=iterAcquireUs;
        Stats st;
        g_gpuStart = TICKS_READ();
        rdpq_attach(fb, NULL);
        uint64_t sceneAudio=ddsom::AudioTimeTicks();
#if DDSOM_BENCH_FRAMES
        if (g_layoutPending) { cps2recomp::RdpVideoLayout(); g_layoutPending = false; }
#endif
        RdpVideoDraw(*board, st, fb);
#if DDSOM_HUD
        if (shown[0]) {
            rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_set_scissor(0, 0, res.width, res.height);
            rdpq_set_mode_fill(RGBA32(0, 0, 0, 255));
            rdpq_fill_rectangle(0, 228, res.width, 240);
            rdpq_set_mode_standard();
            rdpq_text_printf(nullptr, FONT_BUILTIN_DEBUG_MONO, 8, 237, "%s", shown);
            rdpq_mode_pop();
        }
#endif
        const uint32_t audioInScene = TICKS_TO_US(ddsom::AudioTimeTicks() - sceneAudio);
        const uint32_t nestedSceneCost = audioInScene + st.cacheWaitUs;
        if (st.sceneUs > nestedSceneCost) pureScene += st.sceneUs - nestedSceneCost;
        if(st.sceneUs>maxScene)maxScene=st.sceneUs;
        ddsom::AudioPoll();
        rdpq_detach_cb(FrameDone, fb);   // sem esperar: a tela recebe o quadro quando o RDP terminar
        rspq_flush();
#ifdef DDSOM_FB_DUMP
        // (medicao: a imagem de alguns quadros no log, para comparar dois builds pixel a pixel; tools/fb2png.py)
        {
            static const uint32_t kShots[] = {DDSOM_FB_DUMP};
            for (uint32_t shot : kShots) {
                if (frames != shot) continue;
                rspq_wait();
                const uint16_t *px = static_cast<const uint16_t *>(fb->buffer);
                static char line[16 + 384 * 4 + 2];
                for (int y = 0; y < int(fb->height); y++) {
                    int n = snprintf(line, sizeof line, "[fb%lu] %03d ", (unsigned long)shot, y);
                    for (int x = 0; x < int(fb->width); x++) n += snprintf(line + n, sizeof line - n, "%04x", px[y * (fb->stride / 2) + x]);
                    debugf("%s\n", line);
                }
            }
        }
#endif
        sumWait += iterAcquireUs;
        sumScene += st.sceneUs;
        sumRects += st.rects;
        sumMisses += st.misses;
        sumUploads += st.uploads;
        cacheWaits += st.cacheWaits;
        cacheWaitUs += st.cacheWaitUs;
        descriptors += st.descriptors;
        backgroundUs += st.backgroundUs;
        phPrep += st.ownPrepUs; phTouch += st.ownTouchUs; phBlitCache += st.cachedBlitUs; phPlaneTiles += st.tiles;
        phQueue += st.queueUs; phOwner += st.ownerUs; phSprite += st.spriteUs; phQueued += st.queued; phResolved += st.resolved; phDrawn++;
        if ((frames & 63) == 0) { // (percorre o heap inteiro: so de vez em quando, e uma estatistica)
            heap_stats_t heap;
            sys_get_heap_stats(&heap);
            if (unsigned(heap.free) < minHeap) minHeap = heap.free;
        }
        if (st.ownershipBytes > maxOwnership) maxOwnership = st.ownershipBytes;
        ownershipFallbacks += st.ownershipFallback;
        presented++;
        }
        uint32_t saveBegin=get_ticks_us();if(ddsom::g_options.save)ddsom::SavePoll(*board);sumSave+=get_ticks_us()-saveBegin;

        uint32_t after=get_ticks_us();const uint32_t iterWallUs=after-iterStart;lastIterUs=iterWallUs>iterAcquireUs?iterWallUs-iterAcquireUs:0;if(int32_t(after-nextLogic)>int32_t(logicPeriod)){resyncUs+=after-nextLogic;nextLogic=after-logicPeriod/2;overruns++;}
        frames++;
        if (++winFrames == 60) {
            const uint32_t now = get_ticks_us();
            const uint32_t fps100 = static_cast<uint32_t>(6000000000ull / (now - winStart ? now - winStart : 1));
            fprintf(stderr, "[DD_SOM_PERF] tlut_map=%d tmem_cache=%d ", tlutMap ? 1 : 0, tmemCache ? 1 : 0);
            fprintf(stderr, "[DD_SOM_PERF] frames=%lu fps100=%lu vblanks=%lu logic_us=%lu scene_walk_us=%lu gpu_wait_us=%lu "
                   "rects=%lu tile_misses=%lu tex_loads=%lu sound_requests=%lu interp_total=%lu\n",
                   (unsigned long)frames, (unsigned long)fps100, (unsigned long)(g_vblanks - vblank0),
                   (unsigned long)(sumLogic / 60), (unsigned long)(sumScene / 60), (unsigned long)(sumWait / 60),
                   (unsigned long)(sumRects / 60), (unsigned long)(sumMisses / 60), (unsigned long)(sumUploads / 60),
                   (unsigned long)board->soundRequests, (unsigned long)board->cpu.interpreted);
            const uint32_t presentFps100 = static_cast<uint32_t>(uint64_t(presented) * 100000000ull / (now - winStart ? now - winStart : 1));
            { // painel: FPS na tela, L logica, S montagem da cena (CPU), W espera do buffer, G RDP (do inicio ao fim do desenho)
                const uint32_t gf = g_gpuFrames ? g_gpuFrames : 1;
                const uint32_t g10 = uint32_t(uint64_t(g_gpuTicks) * 10000ull / TICKS_PER_SECOND / gf);
                g_gpuTicks = 0; g_gpuFrames = 0;
                const uint32_t pf = presented ? presented : 1;
                auto ms10 = [](uint64_t us, uint32_t n) { return uint32_t(us / n / 100); };
                const uint32_t l10 = ms10(sumLogic, 60), s10 = ms10(sumScene, pf), w10 = ms10(sumWait, pf);
                snprintf(shown, sizeof(shown), "%lu.%lu L%lu.%lu S%lu.%lu W%lu.%lu G%lu.%lu%s",
                         (unsigned long)(presentFps100 / 100), (unsigned long)(presentFps100 % 100 / 10),
                         (unsigned long)(l10 / 10), (unsigned long)(l10 % 10), (unsigned long)(s10 / 10), (unsigned long)(s10 % 10),
                         (unsigned long)(w10 / 10), (unsigned long)(w10 % 10), (unsigned long)(g10 / 10), (unsigned long)(g10 % 10),
                         skipDrawEnabled ? " *" : "");
            }
            debugf("[DDSOM_AUDIT] logic_frames=%lu skipped=%lu max_logic_us=%lu max_scene_us=%lu max_debt_us=%lu audio_us=%lu acquire_us=%lu save_us=%lu sound_overflow=%u rom_reads=%lu rom_misses=%lu dispatch_misses=%lu\n",
                (unsigned long)logicFrames,(unsigned long)skipped,(unsigned long)maxLogic,(unsigned long)maxScene,(unsigned long)maxDebt,
                (unsigned long)(sumAudio/60),(unsigned long)(sumAcquire/60),(unsigned long)(sumSave/60),board->soundOverflows,
                (unsigned long)g_romData.reads,(unsigned long)g_romData.misses,(unsigned long)g_perf.dispatchMiss68);
            debugf("[DDSOM_CLOCK] logic_fps100=%lu tick_us=%lu present_fps100=%lu\n",(unsigned long)(uint64_t(winLogic)*100000000/(now-winStart?now-winStart:1)),(unsigned long)(winLogic?sumLogic/winLogic:0),(unsigned long)(uint64_t(presented)*100000000/(now-winStart?now-winStart:1)));presented=0;
            winLogic=0;
            debugf("[DDSOM_STATE] pc=%06lx sound_pending=%u\n",(unsigned long)board->cpu.pc,board->soundWrite - board->soundRead);
            ddsom::AudioReport();RomCacheReport();
            debugf("[DDSOM_RENDER] ci4_descriptors=%u cache_waits=%u cache_wait_us=%u bg_us=%u "
                   "min_heap=%u ownership_bytes=%u ownership_fallbacks=%u\n",
                   descriptors, cacheWaits, cacheWaitUs, backgroundUs, minHeap, maxOwnership, ownershipFallbacks);
            { const uint32_t d = phDrawn ? phDrawn : 1; // fases da cena por quadro desenhado (us)
              debugf("[DDSOM_SCENE] drawn=%lu bg_us=%lu queue_us=%lu owner_us=%lu sprite_us=%lu tiles=%lu resolved=%lu own_prep_us=%lu own_touch_us=%lu cache_blit_us=%lu plane_tiles=%lu\n",
                (unsigned long)phDrawn,(unsigned long)(backgroundUs/d),(unsigned long)(phQueue/d),(unsigned long)(phOwner/d),
                (unsigned long)(phSprite/d),(unsigned long)(phQueued/d),(unsigned long)(phResolved/d),
                (unsigned long)(phPrep/d),(unsigned long)(phTouch/d),(unsigned long)(phBlitCache/d),(unsigned long)(phPlaneTiles/d));
              phQueue = phOwner = phSprite = phQueued = phResolved = phDrawn = phPrep = phTouch = phBlitCache = phPlaneTiles = 0; }
            cacheWaits = cacheWaitUs = descriptors = backgroundUs = ownershipFallbacks = 0;
            debugf("[DDSOM_PURE_COST] logic_us=%llu scene_us=%llu resyncs=%lu resync_us=%llu\n",(unsigned long long)(pureLogic/60),(unsigned long long)(pureScene/60),(unsigned long)overruns,(unsigned long long)resyncUs);pureLogic=pureScene=0;
            maxLogic=maxScene=maxDebt=0;sumAudio=sumAcquire=sumSave=0;
            vblank0 = g_vblanks;
            winFrames = 0;
            winStart = now;
            sumLogic = sumScene = sumWait = 0;
            sumRects = sumMisses = sumUploads = 0;
        }
#if DDSOM_BENCH_FRAMES
#ifndef DDSOM_SAMPLE_FROM
#define DDSOM_SAMPLE_FROM 0 // (0: sem amostragem; o timer de 10 kHz e o perfil por rotina custam ~25% da CPU e
                            // falseiam a medicao, entao so com SAMPLE_FROM=N no make)
#endif
#ifndef DDSOM_SAMPLE_TO
#define DDSOM_SAMPLE_TO DDSOM_BENCH_FRAMES
#endif
        if (DDSOM_SAMPLE_FROM && frames == DDSOM_SAMPLE_FROM) {
            static bool started = false;
            if (!started) { started = true; timer_init(); new_timer(TICKS_FROM_US(97), TF_CONTINUOUS, SampleTimer); g_sampling = true; }
            g_profileNative = true; // (o perfil por rotina do jogo so nesta janela)
        }
        if (frames == DDSOM_SAMPLE_TO && g_sampling) { g_sampling = false; g_profileNative = false; SampleReport(); }
#endif
        if(DDSOM_BENCH_FRAMES&&frames>=DDSOM_BENCH_FRAMES){ReportNativeProfile();debugf("[DDSOM_BENCH_DONE] frames=%lu\n",(unsigned long)frames);for(;;)wait_ms(1000);}
    }
}







