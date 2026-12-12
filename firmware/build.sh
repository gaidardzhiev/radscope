#!/bin/sh
# Copyright (C) 2026 Ivan Gaydardzhiev
# SPDX-License-Identifier: GPL-3.0-only

set -eu
[ $# -ge 4 ] || {
	printf 'usage: firmware/build.sh <radpro tree> <cmsis_device_f1> <cmsis_core> <output prefix> [-DPULSE_LOG]\n' >&2
	printf 'compile the fnirsi-gc03-en target with arm-none-eabi-gcc, without PlatformIO, and\nprint its size; the result has no checksum and is not a flashable image\n' >&2
	exit 2
}
r=$1/platform.io
dev=$2
core=$3
out=$4
shift 4
cc=${CC:-arm-none-eabi-gcc}
for p in fadd=qfp_fadd fsub=qfp_fsub fmul=qfp_fmul fdiv=qfp_fdiv f2iz=qfp_float2int f2uiz=qfp_float2uint i2f=qfp_int2float \
	ui2f=qfp_uint2float fcmpeq=cmath_fcmpeq fcmplt=cmath_fcmplt fcmple=cmath_fcmple fcmpge=cmath_fcmpge fcmpgt=cmath_fcmpgt fcmpun=cmath_fcmpun; do
	set -- "$@" "-Wl,--defsym,__aeabi_$p"
done
set -- "$@" $(tr -d '\r' < "$r/platformio.ini" | sed -n '/^\[fnirsi-gc03\]/,/^board_build/ s/^ *\(-D[A-Za-z0-9_=]*\)$/\1/p')
sed 's/^\(cmath_[a-z]*\):/.thumb_func\n\1:/' "$r/lib/qfplib/qfplib-ext.s" > "$out.ext.s"
$cc -mcpu=cortex-m3 -mthumb -Os -std=gnu11 -flto -ffunction-sections -fdata-sections -fno-move-loop-invariants -fno-inline-small-functions \
	-fno-schedule-insns2 -fno-tree-dominator-opts -Wall -nostartfiles \
	-DSTM32 -DSTM32F1 -DSTM32F103xE -DCH32 -DCH32F2 -DFLASH_BASE_=0x08000000 -DFLASH_SIZE_=0x40000 -DFLASH_PAGE_SIZE=0x1000 -DFLASH_WORD_SIZE=0x2 \
	-DQFP -DMCURENDERER_WITHOUT_BITMAP_SUPPORT -DMCUMAX_PAWN_EVAL_DISABLED \
	-DFIRMWARE_SIZE=0xe000 '-DLANGUAGE="en"' '-DSTRINGS="strings/en.h"' '-DFONT_SMALL="fonts/font_small_en_color_21.h"' \
	'-DFONT_MEDIUM="fonts/font_medium_en_color_32.h"' '-DFONT_LARGE="fonts/font_large_color_84.h"' '-DFONT_SYMBOLS="fonts/font_symbols_color.h"' \
	"$@" -Wl,--defsym,logf=qfp_fln -Wl,--defsym,expf=qfp_fexp -Wl,--defsym,sqrtf=qfp_fsqrt \
	-I"$r/src" -I"$r/lib/stm32" -I"$r/lib/mcu-renderer" -I"$r/lib/mcu-max" -I"$r/lib/qfplib" -I"$r/lib/libusb_stm32" \
	-I"$dev/Include" -I"$core/CMSIS/Core/Include" -I"$core/Include" \
	"$r"/src/*.c "$r"/src/extras/*.c "$r"/src/measurements/*.c "$r"/src/peripherals/*.c "$r"/src/stm32/*.c "$r"/src/system/*.c "$r"/src/ui/*.c \
	"$r"/lib/mcu-renderer/*.c "$r"/lib/mcu-max/*.c "$r"/lib/libusb_stm32/*.c "$r"/lib/libusb_stm32/*.S \
	-x assembler-with-cpp "$r/lib/qfplib/qfplib.s" "$out.ext.s" "$dev/Source/Templates/gcc/startup_stm32f103xe.s" \
	-x none "$dev/Source/Templates/system_stm32f1xx.c" -Wl,--gc-sections -Wl,-Map,"$out.map" -T "$r/scripts/gc03.ld" -o "$out.elf"
${cc%gcc}objcopy -O binary "$out.elf" "$out.bin"
${cc%gcc}size "$out.elf"
n=$(wc -c < "$out.bin" | tr -d ' ')
printf '%s: %s of %s bytes\n' "$out.bin" "$n" $((0xe000 - 4))
[ "$n" -le $((0xe000 - 4)) ]
