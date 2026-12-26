// SPDX-License-Identifier: GPL-3.0-only
// Codigo frio do 68000 no N64: as rotinas que nao estao na lista das residentes (port_n64/resident.txt), traduzidas e
// compiladas como o resto, mas guardadas na ROM em grupos. Nao cabem todas na RAM, entao cada grupo vai para uma das
// vagas do topo da RAM quando o jogo entra nele (DMA da ROM, sem heap, e os enderecos corrigidos para a vaga pela
// lista que tools/cold_reloc.py deixou no arquivo). Codigo nativo sempre; nada e interpretado.
#pragma once
#include <cstdint>
#include "native.h"

namespace cps2recomp::cold {

constexpr uint32_t kSlots = 20;                              // (com duas o jogo recarregava seis grupos por quadro nas fases do meio)
constexpr uint32_t kSlotBytes = 0x9000;                      // 36 KB por vaga (o build confere o tamanho dos grupos)
constexpr uint32_t kArenaBytes = kSlots * kSlotBytes;
constexpr uint32_t kStackBytes = 0x10000;                    // (a pilha que a libdragon guarda no topo da RAM)
constexpr uint32_t kArena = 0x80800000u - kStackBytes - kArenaBytes; // 8 MB com o Expansion Pak (obrigatorio)
constexpr uint32_t SlotAddress(uint32_t s) { return kArena + s * kSlotBytes; }

// Reserva as vagas no topo da RAM. Chamar no inicio do main, antes de qualquer outra coisa usar o topo da memoria.
void Init();
// Uma rotina de um grupo ja carregado (nullptr se nao estiver em nenhum): so olha a RAM
NativeFn Loaded(uint32_t pc);
// Carrega o grupo de pc se ele for codigo frio e devolve a rotina (nullptr: pc nao e codigo traduzido)
NativeFn Enter(uint32_t pc);

// Marca a vaga do codigo que vai rodar como ocupada enquanto ele roda (uma vaga ocupada nao e trocada)
extern uint8_t g_busy[kSlots];
struct Pin {
    int slot = -1;
    explicit Pin(NativeFn fn) {
        const uint32_t a = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(fn)) - kArena;
        if (a < kArenaBytes) { slot = static_cast<int>(a / kSlotBytes); ++g_busy[slot]; }
    }
    ~Pin() { if (slot >= 0) --g_busy[slot]; }
};

} // namespace cps2recomp::cold
