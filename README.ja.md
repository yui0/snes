# sfc

### 純粋な C99 で書かれたポータブルなスーパーファミコンエミュレータ。ネイティブでもブラウザでも動作。

[![License: MIT](https://img.shields.io/badge/license-MIT-5b5bd6.svg)](LICENSE)

[English](README.md)

**sfc は、単一の C99 コアで書かれたスーパーファミコン / SNES エミュレータです。**
65816 CPU、S-PPU（モード 0〜7）、SPC700 + S-DSP、DMA/HDMA、主要なカートリッジ拡張チップをエミュレートします。
同じソースから、ヘッドレスのネイティブ実行ファイルと、WebAssembly によるブラウザプレイヤー（`web/index.html`）をビルドできます。

> [!IMPORTANT]
> **実験的なソフトウェアです。** サイクル精度ではなく、タイトルによっては表示やタイミングの乱れがあります。
> ROM は同梱していません。ご自身で合法的に入手したものをお使いください。

<p align="center">
  <img src="shots/f-zero-race.png" width="48%" alt="F-ZERO のレース画面（Mode 7）">
  &nbsp;
  <img src="shots/super-mario-world.png" width="48%" alt="スーパーマリオワールドのイントロ">
</p>

## 特徴

- 依存ライブラリなしの C99 コア（`src/sfc.h` が公開 API）
- LoROM / HiROM / ExHiROM、バッテリーバックアップ SRAM、NTSC / PAL
- 拡張チップ: SuperFX、SA-1、S-DD1、OBC-1、Cx4 は内蔵。DSP-1 は計算を内蔵（ファームウェア不要、`dsp1.rom` があればそちらを実行）。DSP-2/3/4 と ST010/ST011 は uPD77C25 / uPD96050 コアでチップ自身のファームウェアを実行します（下記）。SPC7110 は検出のみ・未対応
- ステートセーブ / ロード、32 kHz ステレオ音声
- Web プレイヤー: `file://` から開ける単一ファイル構成、キーボード / ゲームパッド / タッチ操作、SRAM は `localStorage` に保存。ROM は端末の外に出ません

## ビルド

```bash
make        # ネイティブ（build/sfc）
make web    # WebAssembly（web/sfc.js）。Emscripten が必要
make clean
```

`web/sfc.js` はリポジトリに含まれているので、Emscripten なしでも Web プレイヤーを使えます。

## 使い方

**Web:** `web/index.html` をブラウザで開き、`.sfc` / `.smc` をドロップします。

| 入力 | キー |
|---|---|
| 十字キー | 方向キー |
| A / B | X / Z |
| X / Y | S / A |
| L / R | Q / W |
| START / SELECT | Enter / Shift |
| ステート保存 / 読込 | F5 / F7 |

**ヘッドレス:** `build/sfc rom.sfc 600 out.ppm` で 600 フレーム実行し、最終フレームを PPM に出力します。

## コプロセッサのファームウェア

DSP-1/2/3/4 と ST010/ST011 は、チップ内蔵のプログラムを実行する NEC 製 DSP です。sfc はプロセッサ自体をエミュレートし、
そのプログラム（`dsp1.rom` / `dsp2.rom` / `dsp3.rom` / `dsp4.rom` / `st010.rom` / `st011.rom`）を読み込んで動かします。
**ファームウェアは同梱していません。** お持ちのカートリッジからダンプしたものを使ってください。
ヘッドレス実行では ROM と同じフォルダ（または `$SFC_FIRMWARE`）、Web プレイヤーではゲームと一緒に `.rom` をドロップします。
実ファームウェアでの動作は未確認です。

## ライセンス

[MIT](LICENSE)。Copyright © 2026 Yuichiro Nakada / Project sfc。
「スーパーファミコン」「Super Nintendo」およびゲームタイトルは各権利者の商標です。本プロジェクトは任天堂とは無関係です。
