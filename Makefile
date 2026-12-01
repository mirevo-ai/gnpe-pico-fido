# GNPE Pico Fido 補助タスク。
#
# make lcd                       同梱の元絵（assets/lcd-source.jpg）から LCD ヘッダを再生成
# make lcd IMG=自分の画像.jpg     自分の画像から再生成
# make lcd IMG=x.jpg ARGS="--box 0 0 400 700 --center-x 300"
#                                切り出し位置などを追加指定（tools/swap_lcd_image.py の引数）
#
# 再生成の本体は tools/swap_lcd_image.py。ヘッダ2本と board_gnpe.c の
# Ken Burns パスを更新し、preview/ に表示シミュレーションを出す。
# ビルド自体は ./build.sh（この Makefile は LCD 再生成の入口だけを担う）。

IMG ?= assets/lcd-source.jpg
ARGS ?=

.PHONY: lcd
lcd:
	python3 tools/swap_lcd_image.py $(IMG) $(ARGS)
