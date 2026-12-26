# Simulador do PC: a logica do jogo traduzida (sem codigo frio) com a placa do port, sem N64. Ver README.md
R := $(abspath ../..)
W := $(R)/work/ddsom
G := $(W)/pc
O := $(W)/pc_obj
FLAGS := -std=gnu++20 -O1 -w -ffunction-sections -fdata-sections -fno-strict-aliasing -DDDSOM_NATIVE_BOARD=1 \
	-DDDSOM_NATIVE_TIME=1 -DDDSOM_DIRECT_AUDIO_TEST -DDDSOM_DIRECT_SAVE_TEST -DROOT='"$(R)"' \
	-I$(R)/runtime -I$(R)/machine -I$(R)/port_n64 -I$(G) -I$(R)/recomp-common
CORE := m68k eeprom recomp game no_game board lift_sprites
GEN := $(patsubst $(G)/%.cpp,%,$(wildcard $(G)/native_*.cpp))
vpath %.cpp . $(R)/machine $(R)/runtime $(R)/port_n64 $(G)
all: joga explora
traduz:
	cd $(R) && python3 tools/recomp.py --program $(W)/program.bin --entries $(R)/port_n64/native_entries.txt --out $(G) \
		--limit 400000 --hook-sources port_n64 --native-time --data $(W)/program.bin.data --guess $(W)/guesses.txt \
		--promote-regs --promote-only $(R)/port_n64/promote_regs.txt --promote-max 6 --cache-counter --base-register a5=FF8000
joga: $(patsubst %,$(O)/%.o,joga $(CORE) $(GEN))
	g++ -Wl,--gc-sections -o $@ $^
# (explora anota as rotinas executadas: as traduzidas sao compiladas com -finstrument-functions)
explora: $(patsubst %,$(O)/%.o,explora $(CORE)) $(patsubst %,$(O)/i_%.o,$(GEN))
	g++ -Wl,--gc-sections -o $@ $^
$(O)/i_%.o: %.cpp
	@mkdir -p $(O)
	g++ $(FLAGS) -finstrument-functions -c $< -o $@
$(O)/%.o: %.cpp
	@mkdir -p $(O)
	g++ $(FLAGS) -c $< -o $@
.PHONY: all traduz
