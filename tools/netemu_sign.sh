#!/bin/bash
# Re-sign the patched PS2 emulator as the original (LV2 SELF, key revision 0,
# auth id 1020000401000001, vendor 02000003, app version 4.78), with scetool
# and the public keys Mamba ships (PS2_EMU/ps2emu_stage1_file/data).
# usage (WSL): netemu_sign.sh <scetool dir> <keys data dir> <in.elf> <out.self>
set -e
SCE="$1"; KEYS="$2"; IN="$3"; OUT="$4"
cd "$SCE"
rm -rf data && cp -r "$KEYS" data
./scetool --sce-type=SELF --compress-data=TRUE --skip-sections=TRUE \
  --key-revision=0 --self-type=LV2 --self-auth-id=1020000401000001 \
  --self-vendor-id=02000003 --self-app-version=0004007800000000 \
  --self-fw-version=0004007800000000 \
  --self-cap-flags=00000000000000000000000000000000000000000000007B0000000100000000 \
  --encrypt "$IN" "$OUT"
./scetool --print-infos "$OUT" | head -40
