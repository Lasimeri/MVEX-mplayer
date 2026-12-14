# MVEX-mplayer Master Build & Strict KNC ISA / Zero-x87 Enforcement Makefile
# Project root: /media/1TB-NVMe/MVEX-mplayer/

PHICLANG   ?= phiclang
KNC_LD     ?= $(HOME)/.local/opt/phiclang/bin/ld.lld
TCC        ?= tcc
CARGO      ?= cargo

KNC_CFLAGS := -O3 -fno-pie -mno-x87 -ffreestanding -fno-builtin -fno-stack-protector \
              -Wall -Wextra -Werror -Icommon -Iknc/runtime -Iknc/asm -Iknc/src -Iknc/vp9 \
              -Iknc/opus -Iknc/opus/include -Iknc/opus/celt
VP9_CFLAGS := -O3 -fno-pie -mno-x87 -ffreestanding -fno-builtin -fno-stack-protector \
              -Wall -Wextra -Icommon -Iknc/runtime -Iknc/asm -Iknc/src -Iknc/vp9
OPUS_CFLAGS := -O3 -fno-pie -mno-x87 -ffreestanding -fno-builtin -fno-stack-protector \
               -DHAVE_CONFIG_H -Iknc/opus -Iknc/opus/include -Iknc/opus/celt -Iknc/runtime -Icommon \
               -Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -Wno-unused-variable
KNC_AFLAGS := -mno-x87
KNC_LDFLAGS := -nostdlib -static -no-pie -Wl,--build-id=none

KNC_ASM_SRCS := knc/runtime/knc_rt.S \
                knc/asm/mvex_mem.S \
                knc/asm/mvex_idct.S \
                knc/asm/mvex_video.S \
                knc/asm/mvex_audio.S \
                knc/asm/mvex_celt.S \
                knc/asm/mvex_vp9.S \
                knc/asm/mvex_vp9_lf.S

KNC_C_SRCS   := knc/runtime/knc_rt.c \
                knc/src/mvex_tables.c \
                knc/src/dec_mjpeg.c \
                knc/src/demux_webm.c \
                knc/src/dec_webm_vp9.c \
                knc/src/dec_opus_celt.c \
                knc/src/demux_containers.c \
                knc/src/dec_flac.c \
                knc/src/engine_main.c

VP9_C_SRCS   := knc/vp9/vp9.c \
                knc/vp9/vp9_bool.c \
                knc/vp9/vp9_compressed.c \
                knc/vp9/vp9_partition.c \
                knc/vp9/vp9_intra.c \
                knc/vp9/vp9_intra_mode.c \
                knc/vp9/vp9_token.c \
                knc/vp9/vp9_coeff.c \
                knc/vp9/vp9_tables.c \
                knc/vp9/vp9_transform.c \
                knc/vp9/vp9_keytile.c \
                knc/vp9/vp9_intertile.c \
                knc/vp9/vp9_prob.c \
                knc/vp9/vp9_mv.c \
                knc/vp9/vp9_inter_predict.c \
                knc/vp9/vp9_subpel_table.c \
                knc/vp9/vp9_loopfilter.c

OPUS_C_SRCS  := $(wildcard knc/opus/celt/*.c)

KNC_ASM_OBJS := $(patsubst %.S,build/%.o,$(notdir $(KNC_ASM_SRCS)))
KNC_C_OBJS   := $(patsubst %.c,build/%_c.o,$(notdir $(KNC_C_SRCS)))
VP9_C_OBJS   := $(patsubst %.c,build/%_vp9.o,$(notdir $(VP9_C_SRCS)))
OPUS_C_OBJS  := $(patsubst %.c,build/%_opus.o,$(notdir $(OPUS_C_SRCS)))

.PHONY: all knc audit ui deploy clean

all: knc audit ui

knc/src/mvex_tables.c: tools/gen_tables.c
	$(TCC) -lm -run tools/gen_tables.c $@

build/knc_rt.o: knc/runtime/knc_rt.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
build/mvex_mem.o: knc/asm/mvex_mem.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
build/mvex_idct.o: knc/asm/mvex_idct.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
build/mvex_video.o: knc/asm/mvex_video.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
build/mvex_audio.o: knc/asm/mvex_audio.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
build/mvex_celt.o: knc/asm/mvex_celt.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
knc/asm/mvex_vp9_lf.S: tools/gen_mvex_vp9_lf.c
	$(TCC) -Wall -Werror -run tools/gen_mvex_vp9_lf.c $@

build/mvex_vp9.o: knc/asm/mvex_vp9.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@
build/mvex_vp9_lf.o: knc/asm/mvex_vp9_lf.S
	@mkdir -p build
	$(PHICLANG) $(KNC_AFLAGS) -c $< -o $@

build/knc_rt_c.o: knc/runtime/knc_rt.c knc/runtime/knc_rt.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/mvex_tables_c.o: knc/src/mvex_tables.c
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/dec_mjpeg_c.o: knc/src/dec_mjpeg.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/demux_webm_c.o: knc/src/demux_webm.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/dec_webm_vp9_c.o: knc/src/dec_webm_vp9.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/dec_opus_celt_c.o: knc/src/dec_opus_celt.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/demux_containers_c.o: knc/src/demux_containers.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/dec_flac_c.o: knc/src/dec_flac.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@
build/engine_main_c.o: knc/src/engine_main.c knc/src/decoders.h common/mvex_proto.h knc/asm/mvex_kernels.h
	@mkdir -p build
	$(PHICLANG) $(KNC_CFLAGS) -c $< -o $@

build/%_vp9.o: knc/vp9/%.c
	@mkdir -p build
	$(PHICLANG) $(VP9_CFLAGS) -c $< -o $@

build/%_opus.o: knc/opus/celt/%.c
	@mkdir -p build
	$(PHICLANG) $(OPUS_CFLAGS) -c $< -o $@

build/mvex-mplayer-knc: $(KNC_ASM_OBJS) $(KNC_C_OBJS) $(VP9_C_OBJS) $(OPUS_C_OBJS)
	$(KNC_LD) -static --build-id=none $^ -o $@
	@ls -lh $@

knc: build/mvex-mplayer-knc

audit: build/mvex-mplayer-knc tools/mvex_audit.c
	$(TCC) -run tools/mvex_audit.c build/mvex-mplayer-knc

ui:
	cd ui && $(CARGO) build --release --offline

deploy: knc audit
	phi run sh -c 'killall -9 mvex-mplayer-knc 2>/dev/null || true; rm -f /tmp/mvex-mplayer/mvex-mplayer-knc; mkdir -p /tmp/mvex-mplayer'
	phictl put --socket /run/user/1000/phictl/control.sock build/mvex-mplayer-knc /tmp/mvex-mplayer/mvex-mplayer-knc --mode 0755
	phi run sh -c '/tmp/mvex-mplayer/mvex-mplayer-knc >/tmp/mvex-mplayer/knc.log 2>&1 </dev/null & sleep 0.4; ps w | grep mvex-mplayer-knc | grep -v grep; cat /tmp/mvex-mplayer/knc.log'

clean:
	rm -rf build/* knc/src/mvex_tables.c
