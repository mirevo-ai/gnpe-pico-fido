#!/usr/bin/env bash
# GNPE Pocket-Dongle-S3 向け Pico Fido 改変ファームウェアのビルドスクリプト。
#
# 手順:
#   1. pico-fido を固定コミットで clone（済みなら再利用し、追跡ファイルを初期化）
#   2. サブモジュール初期化
#   3. patches/ を適用し、src/fido/ の新規ファイル3点を配置
#   4. USB ID を差し替え（既定は pid.codes Test PID 1209:0001。
#      環境変数 FIDO_USB_VID / FIDO_USB_PID で上書き可）
#   5. 再現性固定（日時・パス・プロジェクト版を埋め込まない）を効かせ、
#      ESP-IDF v5.5.1 でクリーンビルドし、書き込み用 .bin にマージ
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

# --- 再現性: ツールが読み得る時計・ロケール・乱数種を全部固定する ----------
# 同一ソース・同一条件なら同一ハッシュになることが配布時の照合手段。
# SOURCE_DATE_EPOCH は固定値（上書きされても既定はこの値）。
export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1798243200}" # 2026-12-26T00:00:00Z
export ZERO_AR_DATE=1
export TZ=UTC
export LC_ALL=C
export PYTHONHASHSEED=0
# 並列度で生成順序が揺れないよう固定（配置順序は生成系が決めるが念のため）
export CMAKE_BUILD_PARALLEL_LEVEL=2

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

# --- 4. USB VID/PID の差し替え ----------------------------------------------
# 上流 v8.0 は CMakeLists.txt に set(USB_VID 0x2E8A) / set(USB_PID 0x10FE) を
# 直接書いており環境変数を読まないため、行を書き換える。
# 既定は手元・CI とも pid.codes Test PID (1209:0001)。これは私的テスト
# 専用で、この ID のバイナリは再配布・販売・製品搭載不可。
# 自前 PID の割り当てが下りたら、ここの既定と CI のリポジトリ変数を
# 割り当て ID に変更して push すること（それまではテストビルド扱い）。
FIDO_USB_VID="${FIDO_USB_VID:-0x1209}"
FIDO_USB_PID="${FIDO_USB_PID:-0x0001}"
sed -i "s/^set(USB_VID .*/set(USB_VID $FIDO_USB_VID)/" CMakeLists.txt
sed -i "s/^set(USB_PID .*/set(USB_PID $FIDO_USB_PID)/" CMakeLists.txt
echo "USB_VID: $FIDO_USB_VID"
echo "USB_PID: $FIDO_USB_PID"
grep -E '^set\(USB_(VID|PID) ' CMakeLists.txt

# --- 4b. 再現性固定と管理コンポーネント版の固定 ------------------------------
# CONFIG_APP_REPRODUCIBLE_BUILD は説明子へのビルド日時埋め込みを止め
# （APP_COMPILE_TIME_DATE が依存で落ちる）、パス隠しマクロを有効化する。
# CONFIG_APP_EXCLUDE_PROJECT_VER_VAR は git 由来のプロジェクト版文字列を
# 説明子から外す。sdkconfig.defaults へ追記し、後段で sdkconfig と
# build/ を消してから生成し直すので、古い設定が残って揺れることはない。
if ! grep -q '^CONFIG_APP_REPRODUCIBLE_BUILD=y' sdkconfig.defaults; then
    cat >> sdkconfig.defaults <<'EOF'

# Reproducible build (gnpe-pico-fido): no compile date/time or project
# version in descriptors, hide build paths. Same source, same hash.
CONFIG_APP_REPRODUCIBLE_BUILD=y
CONFIG_APP_EXCLUDE_PROJECT_VER_VAR=y
EOF
fi
# 管理コンポーネントは上流マニフェストが ^1.7.6 のような範囲指定のため、
# ロックが無いと取得時期で版が動き、同一ソースでもハッシュが変わる。
# リポジトリ同梱の dependencies.lock で版とハッシュを固定する。
cp "$REPO_ROOT/dependencies.lock" dependencies.lock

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

# ESP-IDF の版違いはそのまま別バイナリになる。v5.5.1 以外では止める。
IDF_VER=""
if [ -n "${IDF_PATH:-}" ] && [ -f "$IDF_PATH/version.txt" ]; then
    IDF_VER="$(cat "$IDF_PATH/version.txt")"
elif [ -n "${IDF_PATH:-}" ] && [ -f "$IDF_PATH/tools/cmake/version.cmake" ]; then
    # ソースツリーには version.txt が無い場合があるため cmake 定義から読む
    IDF_VER="v$(sed -n 's/^set(IDF_VERSION_MAJOR \([0-9]*\))/\1/p' "$IDF_PATH/tools/cmake/version.cmake").$(sed -n 's/^set(IDF_VERSION_MINOR \([0-9]*\))/\1/p' "$IDF_PATH/tools/cmake/version.cmake").$(sed -n 's/^set(IDF_VERSION_PATCH \([0-9]*\))/\1/p' "$IDF_PATH/tools/cmake/version.cmake")"
fi
if [ -n "$IDF_VER" ]; then
    echo "esp-idf: $IDF_VER ($IDF_PATH)"
    if [ "$IDF_VER" != "v5.5.1" ]; then
        echo "ERROR: ESP-IDF は v5.5.1 固定です（検出: $IDF_VER）。" >&2
        echo "版が違うと同一ソースでもハッシュが変わります。" >&2
        exit 1
    fi
fi
if command -v xtensa-esp32s3-elf-gcc >/dev/null 2>&1; then
    echo "compiler: $(xtensa-esp32s3-elf-gcc --version | head -1)"
fi
echo "SOURCE_DATE_EPOCH: $SOURCE_DATE_EPOCH"

# 古い sdkconfig / build が残ると設定や生成物が引き継がれて揺れるため、
# 毎回クリーンに生成し直す（CI は元々クリーン。手元も条件を揃える）。
rm -rf build sdkconfig sdkconfig.old

idf.py -G Ninja set-target esp32s3
idf.py -G Ninja build

# フラッシュ書き込み用にブートローダ等を 0x0 起点の単一イメージへマージ
(cd build && esptool.py --chip esp32s3 merge_bin -o "$OUT_BIN" @flash_args)

echo "=== build artifact ==="
ls -l "$OUT_BIN"
sha256sum "$OUT_BIN"
