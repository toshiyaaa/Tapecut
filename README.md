# Tapecut

2CH（ステレオ）とモノラルの音声を編集する Windows アプリです。元のファイルは書き換えない非破壊編集で、切り取り・貼り付け・フェード・エフェクトをかけて、WAV・AIFF・MP3 に書き出します。

- **非破壊編集**：元のファイルはそのまま。編集の内容はプロジェクトファイル（`.tapecut`）に保存し、何段でも元に戻せます。
- **カット時のフェードが簡単**：範囲を削除・貼り付けしたつなぎ目に、自動でクロスフェード（またはフェードアウト／フェードイン）をかけます（長さとカーブは選べます）。範囲を選んでボタンを押すだけでフェードイン・フェードアウト。波形の角の四角をドラッグしても付けられます。
- **2CH → 1CH**：L＋R を混ぜる・L だけ・R だけ。
- **位相反転・左右のレベル**：位相は L・R・1CH それぞれ。L と R の音量差は ±12 dB で調整できます。パンも L と R を別々に動かせます。
- **L・R の分割書き出し**：ステレオの左右を、2 つのモノラルファイルに。
- **瞬間的ピークリダクション**：「プチッ」という電気的ノイズや、マイクをたたいた音・拍手などの一瞬のピークを探し、波形から抑えます（元のファイルは変えず、あとから戻せます）。
- **DC オフセットの除去**：波形全体のずれを自動で測って取り除きます。
- **簡易ノイズ除去**：ノイズだけの部分を選んで学習（または自動で探す）。
- **エフェクト**：ゲート・6 バンド EQ・ディエッサー・コンプレッサー・リミッター（先読み付き）・マスターゲイン・ディザー除去。アナログ機器のようなつまみ・スイッチ・ランプと、針の GAIN REDUCTION メーター・LED で操作と動きを確かめられます。
- **ノーマライズ**：ピークを −1 dBFS に、または平均の音量（ラウドネス LUFS・RMS）を目標の値（放送 −24／−23、ポッドキャスト −16、配信 −14 など）に。
- **レベルメーター**：VU メーター（L・R の針、0 VU の基準を選べる）とデジタルのピークメーターを同時に表示。ラウドネス（LUFS）、2CH のときは位相（相関メーターとゴニオメーター）も表示。
- **マーカー**：再生しながら K キーで目印を付け、名前を付けて一覧からすぐに移動。編集しても同じ音についていきます。
- **メディアエクスプローラー**：フォルダーの音声ファイルを長さ・形式つきで一覧し、試聴してから取り込み（ドラッグでも）。名前の変更・ごみ箱へ移動も。
- **エフェクトのプリセット**：設定に名前を付けて保存し、ほかの録音で呼び出し。ファイルでほかの PC へ渡せます。
- **波形の拡大**：横（時間）と縦（音量、最大 +48 dB、dBFS の目盛り付き）。
- **使い方の説明**：各部の「?」ボタンで、使い方と合わせ方の目安を表示。ユーザーマニュアル（PDF、日本語・英語）を同梱（`docs/manual`）。ショートカットも豊富です（F1 で一覧）。
- **取り込み・書き出し**：WAV・AIFF・MP3。44.1・48・96・192 kHz、16・24・32 ビット整数・32 ビット浮動小数。取り込むときとプロジェクトを作るときに形式を確認します。
- **高速書き出し**：CPU の全コアで並列に処理し、複数の形式を一度に書き出します。
- ダーク／ライト、日本語／英語。

インストーラーは https://apps.fhs.co.jp/tapecut/ で配布しています。

## 動作環境

- x64 版：Windows 10 / 11（Intel・AMD の CPU の PC）
- ARM64 版：Windows 11（ARM の CPU の PC）

## ビルド

必要なもの：Visual Studio 2022 以降（C++）、CMake 3.21 以上、Ninja、Qt 6.8 以上（MSVC 2022 64-bit または ARM64、Qt SVG を含む）、Inno Setup 6、Python 3（翻訳の更新のみ）。

```bat
scripts\build.cmd
scripts\build.cmd arm64
```

結果は `build-x64` と `build-arm64` に入ります。`QT_ROOT` を設定すると Qt の場所を変えられます（既定 `C:\Qt-oss\6.8.3\msvc2022_64`、ARM64 は `msvc2022_arm64`）。x64 版は ARM64 の Windows 11 の上でも作れます。

インストーラー（`build-x64\installer\Tapecut-<版>-Setup.exe`、`build-arm64\installer\Tapecut-<版>-arm64-Setup.exe`）：

```powershell
pwsh scripts\build-manual.ps1      # マニュアルを変えたとき：docs\manual の PDF を作り直す（Microsoft Edge）
pwsh scripts\package.ps1
pwsh scripts\package.ps1 -Arch arm64
# コード署名する場合
$env:TAPECUT_SIGN_THUMBPRINT = '<証明書の拇印>'; pwsh scripts\package.ps1
```

MP3（LAME 3.100）、サンプリング周波数の変換（libsamplerate 0.2.2）、MP3 の読み込み（minimp3）は `third_party/` のソースから一緒にビルドします。入手先と SHA-256 は `third_party/SOURCES.md` にあります。

## 翻訳

```powershell
cmake --build build-x64 --target update_translations   # i18n\tapecut_ja.ts を更新
python scripts\translate_ja.py                          # 日本語を入れる（訳のない文を表示）
```

## テスト

```powershell
$env:PATH = "C:\Qt-oss\6.8.3\msvc2022_64\bin;$env:PATH"
# 音声処理：ファイル形式の往復・周波数変換・編集・フェード・エフェクト・並列書き出し
build-x64\tapecut_selftest.exe $env:TEMP\tapecut-test
# 画面：取り込み・削除・フェード・各画面の画像・書き出し・再生（−60 dB で 0.8 秒）・保存と読み直し
build-x64\tapecut_uitest.exe $env:TEMP\tapecut-ui ja dark
```

## Issue とプルリクエスト

このリポジトリでは Issue とプルリクエストを受け付けていません。質問・不具合の報告は apps@fhs.fukuoka.jp へメールでご連絡ください。

## ライセンス

Tapecut は GNU General Public License version 3 で提供します（[LICENSE](LICENSE)）。同梱する第三者ソフトウェアは [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) を参照してください。

Copyright (C) 2026 TOSHIYA INOUE
