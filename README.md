# Pico Fido for GNPE Pocket-Dongle-S3

ESP32-S3 ドングル **GNPE Pocket-Dongle-S3**（T-Dongle S3 系の共通設計、0.96 インチ ST7735 80×160 LCD 付き）向けに、FIDO2 ファームウェア [Pico Fido](https://github.com/polhenarejos/pico-fido) v8.4 を改変したものです。

上流の素のファームではこのボードの画面が使えないため、次の2点を加えています。

- **画面表示**: LCD ドライバを新規追加し、マスコット画像と状態を表示。起動時は画像を表示し、無操作30秒で描画輝度を段階的に落とすフェードアウト、FIDO 操作が来たら即座に全輝度へ復帰します。表示はマスター画像（192×356）からのバイリニア補間による Ken Burns 風アニメーションです。物理ボタン（BOOT）押し待ちの間は全画面で「ボタン押して！」と表示します（ボタン待ち自体は上流仕様で既定無効です。phy 設定の up_btn 有効化か、後述の FORCE_BUTTON_WAIT ビルドで発生します。資格情報ごとのボタン要求だけでは待ちは始まりません）
- **WebUSB 記述子の除去**: BOS 記述子から WebUSB を外し、Chromium 系ブラウザで接続のたびに出る「Pico Key を検出しました」通知（ランディングページへの誘導）を止めました。FIDO/CTAPHID は WebUSB を使わないため、キーとしての機能に影響はありません

> このファームウェアは **FIDO 認定品ではありません**。中身は汎用マイコン（ESP32）で、専用セキュアエレメントのような耐解析性はありません。位置づけは学習用＋予備キーです。大事なアカウントの本命キーには市販の認定品を使ってください。また、PIN 設定時の本人確認は「所持＋PIN」で、YubiKey のような物理タッチ確認はありません。

## 対象ボードとピン配置

対象は GNPE Pocket-Dongle-S3（ESP32-S3 N16R8、ST7735 80×160、USB-A、BOOT=GPIO0、microSD スロット）。310さんの SpotPear 版など、T-Dongle S3 系の同設計ボードでもピンが同じなら動くはずですが、実機確認は GNPE 版のみです。

| 信号 | GNPE Pocket-Dongle-S3 | （参考）本家 LILYGO T-Dongle S3 |
| --- | --- | --- |
| SCLK | **GPIO10** | GPIO5 |
| MOSI | **GPIO11** | GPIO3 |
| CS（回路図上のネット名は CE1） | **GPIO12** | GPIO4 |
| DC | **GPIO13** | GPIO2 |
| RST | **GPIO14** | GPIO1 |
| バックライト | **GPIO なし（常時点灯配線）** | GPIO38 |

## 焼き方

書き込みイメージはブートローダ＋パーティション込みの統合イメージで、オフセット `0x0` から丸ごと書き込みます。

1. ドングルの BOOT ボタン（GPIO0）を押しながら USB に挿し、ダウンロードモードにします（書き込み中は押し続ける必要はありません。ツール側で接続できれば OK です）
2. esptool で書き込みます（esptool v5 系はハイフン区切り、v4 系はアンダースコア区切りのコマンド名です）

```console
# esptool v5 系
esptool --port COMx --baud 921600 write-flash 0x0 pico_fido_esp32-s3_gnpe.bin

# esptool v4 系
esptool.py --port COMx --baud 921600 write_flash 0x0 pico_fido_esp32-s3_gnpe.bin
```

3. 書き込み後に挿し直すと、PC にセキュリティキーとして認識されます
4. PIN は Windows の「設定 → アカウント → サインイン オプション → セキュリティ キー → 管理」から設定します。PIN は忘れるとリセット（登録済みパスキーの全消去）しかなくなるので、パスワードマネージャー等に控えてください

注意:

- **初回の書き込みで Erase（全消去）をすると、登録済みの資格情報はすべて消え、復元できません**。既に使っているキーへ焼き直す場合は Erase なしで書き込んでください（書き込み範囲がデータ領域を含まないため、通常の焼き直しでは PIN・認証情報は残ります。実機で確認済み）
- 心配な場合は、焼く前に `read-flash` で純正ファームのバックアップを取っておくと安心です

## ビルド方法

土台は pico-fido の **v8.4 タグ（コミット `5410ea25a26a68a2752a149b009b40417c964785`）**、ESP-IDF は **v6.1.1** です。このリポジトリは上流ツリーそのものではなく、差分（`patches/`）と新規ファイル（`src/fido/`）とビルド手順だけを置いています。

### ローカル

前提: ESP-IDF v6.1.1 の環境（`IDF_PATH` が通っていること）、git、ネットワーク（clone 用）。

```console
./build.sh
```

clone → サブモジュール初期化 → パッチ適用 → 新規ファイル配置 → ビルド → マージまでを行い、`dist/pico_fido_esp32-s3_gnpe.bin` とその SHA-256 を出力します。

常時ボタン確認（登録・認証のたびに BOOT ボタン押しが必須、タイムアウト30秒）の個人用ビルドは環境変数で切り替えます。phy 設定（up_btn）の書き込みは不要です。

```console
FORCE_BUTTON_WAIT=1 ./build.sh
```

成果物は `dist/pico_fido_esp32-s3_gnpe_forcebtn.bin` になります。通常版とは別バイナリです（ハッシュも別）。通常版に戻す場合は通常版を焼き直してください。PIN・認証情報はデータ領域にあるため、どちらの焼き直しでも消えません（Erase しないこと）。

注意（再現性）: 同一ソース・同一条件なら同一ハッシュになるよう固定しています。生成系は Ninja 固定（GitHub側 CI は `espressif/idf` コンテナの `export.sh` で同梱 CMake／Ninja が使われるため、手元でもそうします。ninja が PATH に無いと idf.py は黙って Unix Makefiles に落ち、配置順序が変わってハッシュが変わり得るため、`build.sh` は ninja／cmake が無ければエラーで止まります）。あわせて `SOURCE_DATE_EPOCH` 固定、`CONFIG_APP_REPRODUCIBLE_BUILD=y`（説明子へのビルド日時埋め込みなし、パス隠し）、プロジェクト版文字列の除外、管理コンポーネント版の `dependencies.lock` 固定、ESP-IDF v6.1.1 以外での停止、毎回クリーンビルドを行います。署名は付けていません（ランダムソルトでハッシュが毎回変わるため。ソース配布では同一ハッシュの照合が検証手段です）。同一ハッシュを再現したい人は、`export.sh` を通して同梱 Ninja を使うか、同じ版の ninja を自分で作って PATH に入れて使ってください。なお CMake の版は CI コンテナ同梱版（3.30.2）と手元で異なる場合があり、版差がハッシュに効くかどうかは CI との一致実測で確認します。

### GitHub Actions

`.github/workflows/build.yml` が espressif 公式の ESP-IDF v6.1.1 コンテナで `build.sh` を実行し、`.bin` を artifact に上げます。push または手動実行（workflow_dispatch）で走ります。

### USB VID/PID について

上流既定の USB ID は Raspberry Pi の VID `2E8A` ／ PID `10FE` ですが、このリポジトリでは手元・CI とも既定を [pid.codes](https://pid.codes) の Test PID `1209:0001` にしています。Test PID は私的テスト専用で、**この ID のバイナリは再配布・販売・製品搭載ができません**。自前 PID の割り当てが下りたら、既定を割り当て ID に変更して配布版とします。それまではテストビルド扱いです。**自分が所有していない VID/PID のバイナリを配布する権利はありません**（pico-fido の README 参照）。

別の ID でビルドする場合は環境変数で渡してください。

```console
FIDO_USB_VID=0x1209 FIDO_USB_PID=0xXXXX ./build.sh
```

GitHub Actions ではリポジトリ変数 `FIDO_USB_VID` / `FIDO_USB_PID` に設定します（未設定なら Test PID）。

### LCD 画像の差し替え

表示画像は `src/fido/gnpe_lcd_master.h`（192×356 RGB565 の C 配列）です。自分の画像に差し替える場合は `tools/` の変換スクリプトを使います（Pillow が必要）。

```console
python3 tools/make_lcd_master.py <入力画像> src/fido/gnpe_lcd_master.h [x0 y0 x1 y1]
```

静止画表示に作り替える場合の 80×160 用に `tools/make_lcd_image.py` もあります（現在の `board_gnpe.c` はマスター画像方式です）。

### 同梱画像と再生成の記録

同梱のヘッダ2本は、作者の note 記事サムネイル（1376×720）を元絵として生成しました。元絵は `assets/lcd-source.jpg` に同梱してあり、以下のコマンドと数値で、ヘッダの画素データがバイト単位で再現できることを確認済みです（検証環境: Pillow 10.2.0）。

```console
python3 tools/make_lcd_master.py assets/lcd-source.jpg src/fido/gnpe_lcd_master.h 422 0 805 710
python3 tools/make_lcd_image.py assets/lcd-source.jpg gnpe_lcd_image 640
```

マスター側の切り出しボックス (422, 0)–(805, 710) はツールの初期値でもあります。静止画側の `640` はスライス中心の x 座標です。再生成したヘッダと同梱ヘッダで異なるのは生成元を示すコメント行だけで、画素データは完全一致します。

### 絵を入れ替える（補助スクリプト）

ビルド時に画像からヘッダを自動生成する仕組みはありません。ヘッダはソースとして同梱されているので、絵を変えるときは先に補助スクリプトでヘッダを作り直してからビルドします。

```console
python3 tools/swap_lcd_image.py <自分の画像>
```

これで、ヘッダ2本の再生成、`board_gnpe.c` のアニメーション経路の付け替え、`preview/` への表示シミュレーション出力までを一括で行います。切り出し位置を調整する場合は `--box x0 y0 x1 y1`（マスターの切り出し範囲）と `--center-x N`（静止画の中心）を指定してください。プレビューを見て位置を直し、再実行するのが基本の流れです。

同梱の元絵から作り直すだけなら `make lcd` でも同じことができます（自分の画像は `make lcd IMG=<画像>`、追加の指定は `ARGS=` で渡します）。元絵の方がヘッダより新しい状態で `./build.sh` を実行すると、作り直し忘れの警告が出ます（ビルドは止まりませんし、自動でも直しません）。

表示の仕組みと、絵の選び方の目安:

- 実機の LCD は 80×160（縦長、0.96 インチ）です。表示はマスター画像（192×356）の上を、縦横比 1:2 の窓が6秒周期で斜めに漂いながらズームするアニメーション（Ken Burns 風）で、窓の中身がそのまま画面になります
- 窓はズームアウト端ではボックスの高さいっぱい、ズームイン端では高さ約76%まで寄ります。横幅は常にボックスの約93%までしか見えないので、**主役は中央の縦帯（横は中央90%、縦は中央76%程度）に収める**と、どの瞬間でも見切れません。端に置いた要素は「ときどき見える」扱いになります
- 最終解像度が 80×160 しかないため、細い線・小さい文字・細かい模様は潰れます。太い輪郭、はっきりした色分け、コントラストの強い絵が向きます
- 色は RGB565（約6.5万色）です。滑らかなグラデーションは段々（バンディング）が出ます
- バックライトは常時点灯で黒が締まらないため、暗い絵は全体に白っぽく浮いて見えます。明るめ・彩度高めの方が映えます
- 横長の画像でも使えますが、使われるのは縦長の切り出し範囲だけです。最初から縦長構図の画像を用意するか、`--box` で見せたい範囲を指定してください

## 既知の制約

- **バックライトは消灯できません**。このボードはバックライト LED のカソード（LEDK）が 10Ω 抵抗経由で GND に直結されており、制御用の GPIO やトランジスタがありません。電源が入っている限り LED 電流は流れ続けます。対策として、パネル側の表示を止める（DISPOFF＋SLPIN）のではなく、描画輝度を段階的に落とすフェードで「消灯相当」にしています。本当に消したい場合は抵抗の取り外し等のハードウェア改造が必要です
- FIDO 認定品ではなく、物理的な解析への耐性は市販キーに及びません（学習用＋予備キー用途）
- 本人確認は所持＋PIN のみで、タッチ確認はありません
- LCD 初期化に失敗しても FIDO キーとしての動作は止めない作りにしています（表示だけ諦めます）

## ライセンス

Pico Fido および pico-keys-sdk は **AGPLv3**（商用向けデュアルライセンス）です。本リポジトリの改変分も AGPLv3 で公開します。全文は [LICENSE](LICENSE) を参照してください。改変したファームウェアを配布する場合は、AGPLv3 の定める対応ソースコードの提供義務に従ってください。

## 謝意・出典

このボードで Pico Fido を動かす土台は、先行事例に依ります。

- 310さん（satouyoshiaki）「[ESP32でYubiKeyもどきを作ってみた](https://qiita.com/satouyoshiaki/items/fa966aa4b5bf364d6b66)」— Web フラッシャーでキー化するまで
- 310さん（satouyoshiaki）「[YubiKeyもどきに画面表示をつけてみた（補足メモ）](https://qiita.com/satouyoshiaki/items/731c1fed315ae334ce56)」— 自前ビルドでの画面表示
- 4noha「[diy-fido-key](https://github.com/4noha/diy-fido-key)」— LCD ドライバから Secure Boot／Flash Encryption の硬化構成までの実践リポジトリ（LCD ピン値が本機と一致）
- 上流: [polhenarejos/pico-fido](https://github.com/polhenarejos/pico-fido)（[v8.4 リリース](https://github.com/polhenarejos/pico-fido/releases/tag/v8.4)）
- ピン定義の対比基準: [Xinyuan-LilyGO/T-Dongle-S3](https://github.com/Xinyuan-LilyGO/T-Dongle-S3)

経緯と差分の解説記事: Qiita「先行事例を読んで作った自作セキュリティキー ― 残った不満2点をなんとかした話」（公開後にリンクを追記予定）
