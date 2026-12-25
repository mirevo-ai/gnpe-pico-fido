#!/usr/bin/env bash
# GNPE Pocket-Dongle-S3 向け Pico Fido 改変ファームウェアのビルドスクリプト。
#
# 手順:
#   1. pico-fido を固定コミットで clone（済みなら再利用し、追跡ファイルを初期化）
#   2. サブモジュール初期化
#   3. patches/ を適用し、src/fido/ の新規ファイル3点を配置
#   4. 環境変数 FIDO_USB_VID / FIDO_USB_PID があれば USB ID を差し替え
#   5. ESP-IDF v5.5.1 でビルドし、書き込み用 .bin にマージ
#
# 前提: ESP-IDF v5.5.1 の環境（IDF_PATH が通っているか、idf.py が PATH 上にある）。
# GitHub Actions では espressif/idf:v5.5.1 コンテナでそのまま動く。
#
# 出力: dist/pico_fido_esp32-s3_gnpe.bin と、その SHA-256。
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")" && pwd)"
WORK_DIR="${WORK_DIR:-$REPO_ROOT/work}"
DIST_DIR="$REPO_ROOT/dist"
SRC_DIR="$WORK_DIR/pico-fido"
PICO_FIDO_URL="https://github.com/polhenarejos/pico-fido.git"
PICO_FIDO_COMMIT="6ffcb81191c7f4e44337e0eaecc788ba6db03b75" # v8.0 tag
OUT_BIN="$DIST_DIR/pico_fido_esp32-s3_gnpe.bin"

mkdir -p "$WORK_DIR" "$DIST_DIR"

# --- 1-2. ソース取得 -------------------------------------------------------
if [ ! -d "$SRC_DIR/.git" ]; then
    git clone "$PICO_FIDO_URL" "$SRC_DIR"
fi
cd "$SRC_DIR"
git fetch --tags --quiet origin || true
git checkout --quiet "$PICO_FIDO_COMMIT"
# 再実行でも同じ結果になるよう、追跡ファイルへの変更を破棄してから当てる
git checkout -- . || true
git submodule update --init --recursive
git -C pico-keys-sdk checkout -- . || true

# --- 3. パッチと新規ファイル ------------------------------------------------
git apply "$REPO_ROOT/patches/pico-fido-gnpe.patch"
git -C pico-keys-sdk apply "$REPO_ROOT/patches/pico-keys-sdk-webusb.patch"
cp "$REPO_ROOT/src/fido/board_gnpe.c" src/fido/board_gnpe.c
cp "$REPO_ROOT/src/fido/gnpe_lcd_master.h" src/fido/gnpe_lcd_master.h
cp "$REPO_ROOT/src/fido/gnpe_lcd_image.h" src/fido/gnpe_lcd_image.h

# 元絵の方が新しい場合は、ヘッダの作り直し忘れを警告する（自動生成はしない。
# 再生成は `make lcd` または tools/swap_lcd_image.py で明示的に行う）
LCD_SRC="$REPO_ROOT/assets/lcd-source.jpg"
if [ -f "$LCD_SRC" ] && [ "$LCD_SRC" -nt "$REPO_ROOT/src/fido/gnpe_lcd_master.h" ]; then
    echo "WARNING: assets/lcd-source.jpg が src/fido/gnpe_lcd_master.h より新しいです。" >&2
    echo "         LCD の絵は同梱ヘッダの内容でビルドされます。作り直す場合は 'make lcd' を実行してください。" >&2
fi

# --- 4. USB VID/PID の差し替え（任意） --------------------------------------
# 上流 v8.0 は CMakeLists.txt に set(USB_VID 0x2E8A) / set(USB_PID 0x10FE) を
# 直接書いており環境変数を読まないため、指定がある場合だけ行を書き換える。
# 配布用バイナリでは他者の VID/PID を使えないので、pid.codes 等で自前の
# PID を取得してから FIDO_USB_VID=0x1209 FIDO_USB_PID=0xXXXX のように渡すこと。
if [ -n "${FIDO_USB_VID:-}" ]; then
    sed -i "s/^set(USB_VID .*/set(USB_VID $FIDO_USB_VID)/" CMakeLists.txt
    echo "USB_VID overridden: $FIDO_USB_VID"
fi
if [ -n "${FIDO_USB_PID:-}" ]; then
    sed -i "s/^set(USB_PID .*/set(USB_PID $FIDO_USB_PID)/" CMakeLists.txt
    echo "USB_PID overridden: $FIDO_USB_PID"
fi

# --- 5. ビルドとマージ -------------------------------------------------------
if [ -n "${IDF_PATH:-}" ] && [ -f "$IDF_PATH/export.sh" ]; then
    # shellcheck disable=SC1091
    . "$IDF_PATH/export.sh"
elif ! command -v idf.py >/dev/null 2>&1; then
    echo "ERROR: ESP-IDF v5.5.1 が見つかりません。IDF_PATH を設定するか、" >&2
    echo "espressif/idf:v5.5.1 コンテナ内で実行してください。" >&2
    exit 1
fi

# 生成系は Ninja に固定する。GitHub CI は espressif/idf コンテナの
# export.sh で同梱 CMake/Ninja が先頭に来るため Ninja でビルドされる。
# 手元で ninja が PATH に無いと idf.py は黙って Unix Makefiles に落ち、
# 生成系の違いで配置順序が変わり、同一ソースでもハッシュが変わり得る。
# 同一ハッシュを再現したい場合は export.sh を通して同梱 Ninja を使うか、
# 同じ版の ninja を自分で作って PATH に入れること。
command -v ninja >/dev/null 2>&1 || {
    echo "ERROR: ninja が見つかりません。ESP-IDF の export.sh を通してください" >&2
    echo "（CI は同梱 Ninja でビルドします。Make ではハッシュが変わり得ます）" >&2
    exit 1
}
command -v cmake >/dev/null 2>&1 || {
    echo "ERROR: cmake が見つかりません。ESP-IDF の export.sh を通してください。" >&2
    exit 1
}
echo "cmake: $(cmake --version | head -1) ($(command -v cmake))"
echo "ninja: $(ninja --version) ($(command -v ninja))"

idf.py -G Ninja set-target esp32s3
idf.py -G Ninja build

# フラッシュ書き込み用にブートローダ等を 0x0 起点の単一イメージへマージ
(cd build && esptool.py --chip esp32s3 merge_bin -o "$OUT_BIN" @flash_args)

echo "=== build artifact ==="
ls -l "$OUT_BIN"
sha256sum "$OUT_BIN"
