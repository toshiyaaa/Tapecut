# 第三者ソフトウェアの表示

Tapecut（Copyright (C) 2026 TOSHIYA INOUE）は GNU General Public License version 3 で提供します（`Tapecut-LICENSE-GPL-3.0.txt`）。インストーラーには、次の第三者ソフトウェアを同梱しています。

## LAME 3.100（MP3 の書き出し）

- `Tapecut.exe` に組み込んでいます（libmp3lame のみ、ソースからビルド、改変なし）。
- Copyright (c) 1999-2017 The LAME Project ほか。https://lame.sourceforge.io/
- ライセンス：GNU Library General Public License version 2 以降（`lame/COPYING`、`lame/LICENSE`）
- Tapecut 全体のソース（LAME のソースとビルド手順を含む）を公開しているので、LAME を改変版に置き換えて Tapecut を作り直すことができます。

## libsamplerate 0.2.2（サンプリング周波数の変換）

- `Tapecut.exe` に組み込んでいます（改変なし）。
- Copyright (c) 2012-2016, Erik de Castro Lopo; Copyright (c) 2002-2011 Erik de Castro Lopo ほか
- ライセンス：BSD 2-Clause（`libsamplerate/COPYING`）

## minimp3（MP3 の読み込み）

- `Tapecut.exe` に組み込んでいます（改変なし）。https://github.com/lieff/minimp3
- ライセンス：CC0 1.0（パブリックドメイン、`minimp3/LICENSE`）

## Rubber Band Library 4.0.0（タイムシフトの「音楽」）

- `Tapecut.exe` に組み込んでいます（ソースからビルド、改変なし）。https://breakfastquay.com/rubberband/
- Copyright 2007-2024 Particular Programs Ltd.
- ライセンス：GNU General Public License version 2 以降（`rubberband/COPYING`）。Tapecut では version 3 の条件で使っています。

## Qt 6.8.3

- 同梱ファイル：`Qt6Core.dll`、`Qt6Gui.dll`、`Qt6Svg.dll`、`Qt6Widgets.dll` と `platforms/`・`styles/`・`imageformats/` などのプラグイン。Qt の日本語訳（qtbase）は `Tapecut.exe` に入れています
- Copyright (C) The Qt Company Ltd. and other contributors.
- ライセンス：LGPL 3.0 を選択（`qt/LGPL-3.0-only.txt`、その条件が参照する `qt/GPL-3.0-only.txt`）。Qt の EntryPoint は BSD-3-Clause（`qt/BSD-3-Clause.txt`）
- Qt が内部に含むコード（FreeType、HarfBuzz、libpng、PCRE2 など）の著作権と原文：`qt/ATTRIBUTIONS.md`
- ソース：https://download.qt.io/archive/qt/6.8/6.8.3/single/
- Qt は共有ライブラリとして使っています。インストール先の DLL を、互換性のある改変版に置き換えて使うことができます。

## Microsoft Visual C++ ランタイム

- 同梱ファイル：`msvcp140*.dll`、`vcruntime140*.dll`
- Microsoft Visual Studio のライセンス条項で再頒布が認められているファイルを、アプリと同じフォルダーに置いています。

## Inno Setup

- インストーラーとアンインストーラーは Inno Setup で作っています（Copyright (C) 1997-2025 Jordan Russell, Martijn Laan）。Inno Setup License に従います。

## ソースの提供

Tapecut のソースは https://github.com/toshiyaaa/Tapecut で公開します。配布した版に対応するソースは、版ごとのタグ（例 `v1.0.0`）です。`BUILD-INFO.txt` にも記録しています。LAME・libsamplerate・minimp3・Rubber Band Library のソースは同じリポジトリの `third_party/` にあります（入手先と SHA-256 は `third_party/SOURCES.md`）。

配布した版に同梱した GPL / LGPL のソフトウェアについて、対応するソースを請求に応じて提供します。この申し出は、その版を最後に配布した日から少なくとも3年間有効です。製品名・版・必要なソフトウェア名を添えて、配布者（株式会社福岡市民ホールサービス）`apps@fhs.fukuoka.jp` へご連絡ください。電子的な提供は無償です。
