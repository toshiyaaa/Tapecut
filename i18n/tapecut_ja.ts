<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="ja_JP">
    <context>
        <name>tc</name>
        <message>
            <source>%1-bit float</source>
            <translation>%1 ビット浮動小数</translation>
        </message>
        <message>
            <source>16-bit</source>
            <translation>16 ビット</translation>
        </message>
        <message>
            <source>24-bit</source>
            <translation>24 ビット</translation>
        </message>
        <message>
            <source>32-bit integer</source>
            <translation>32 ビット整数</translation>
        </message>
        <message>
            <source>32-bit float</source>
            <translation>32 ビット浮動小数</translation>
        </message>
        <message>
            <source>Audio files (*.wav *.wave *.aif *.aiff *.aifc *.mp3)</source>
            <translation>音声ファイル (*.wav *.wave *.aif *.aiff *.aifc *.mp3)</translation>
        </message>
        <message>
            <source>The file cannot be opened: %1</source>
            <translation>ファイルを開けません：%1</translation>
        </message>
        <message>
            <source>This file type is not supported. Tapecut reads WAV, AIFF and MP3.</source>
            <translation>この種類のファイルには対応していません。Tapecut で読めるのは WAV・AIFF・MP3 です。</translation>
        </message>
        <message>
            <source>Only mono and stereo files can be written.</source>
            <translation>書き出せるのはモノラルとステレオだけです。</translation>
        </message>
        <message>
            <source>The file contains no audio.</source>
            <translation>ファイルに音声が入っていません。</translation>
        </message>
        <message>
            <source>The cache file cannot be written: %1</source>
            <translation>作業用ファイルを書き込めません：%1</translation>
        </message>
        <message>
            <source>Reading the file failed.</source>
            <translation>ファイルの読み込みに失敗しました。</translation>
        </message>
        <message>
            <source>Cancelled.</source>
            <translation>中止しました。</translation>
        </message>
        <message>
            <source>The cache file cannot be written.</source>
            <translation>作業用ファイルを書き込めません。</translation>
        </message>
        <message>
            <source>The cache file cannot be opened.</source>
            <translation>作業用ファイルを開けません。</translation>
        </message>
        <message>
            <source>The cache file cannot be mapped: %1</source>
            <translation>作業用ファイルを読み込めません：%1</translation>
        </message>
        <message>
            <source>The sample rate could not be converted.</source>
            <translation>サンプリング周波数を変換できませんでした。</translation>
        </message>
        <message>
            <source>Linear</source>
            <translation>直線</translation>
        </message>
        <message>
            <source>Equal power</source>
            <translation>等パワー</translation>
        </message>
        <message>
            <source>Fast</source>
            <translation>速い</translation>
        </message>
        <message>
            <source>Slow</source>
            <translation>ゆっくり</translation>
        </message>
        <message>
            <source>S-curve</source>
            <translation>S 字</translation>
        </message>
        <message>
            <source>There is nothing to export.</source>
            <translation>書き出すものがありません。</translation>
        </message>
        <message>
            <source>%1-bit</source>
            <translation>%1 ビット</translation>
        </message>
    </context>
    <context>
        <name>tc::AiffWriter</name>
        <message>
            <source>The audio is too long for an AIFF file (over 4 GB). Use WAV instead.</source>
            <translation>AIFF にするには長すぎます（4 GB 超）。WAV で書き出してください。</translation>
        </message>
    </context>
    <context>
        <name>tc::DeclickDialog</name>
        <message>
            <source>Sensitivity</source>
            <translation>感度</translation>
        </message>
        <message>
            <source>Longest click</source>
            <translation>クリックの長さ（最大）</translation>
        </message>
        <message>
            <source>Time</source>
            <translation>時間</translation>
        </message>
        <message>
            <source>Channel</source>
            <translation>チャンネル</translation>
        </message>
        <message>
            <source>Height</source>
            <translation>高さ</translation>
        </message>
        <message>
            <source>Length</source>
            <translation>長さ</translation>
        </message>
        <message>
            <source>Choose a line to see the place in the waveform. Clear its tick to leave it as it is.</source>
            <translation>行を選ぶと、その場所を波形で表示します。残したいものはチェックを外してください。</translation>
        </message>
        <message>
            <source>only clear ones</source>
            <translation>はっきりしたものだけ</translation>
        </message>
        <message>
            <source>standard</source>
            <translation>標準</translation>
        </message>
        <message>
            <source>faint ones too</source>
            <translation>小さなものまで</translation>
        </message>
        <message>
            <source>Momentary peak reduction</source>
            <translation>瞬間的ピークリダクション</translation>
        </message>
        <message>
            <source>Finds peaks that last only a moment and are not part of the sound, and takes them out of the waveform. The audio file itself is not changed.</source>
            <translation>一瞬だけ飛び出す、余計なピークを探して波形から抑えます。元の音声ファイルは変わりません。</translation>
        </message>
        <message>
            <source>Electric clicks (needle-like, redrawn from both sides)</source>
            <translation>電気的なクリックノイズ（針のような波形。前後から描き直します）</translation>
        </message>
        <message>
            <source>Knocks on the microphone, claps (brought down to the sound around them)</source>
            <translation>マイクをたたいた音・拍手など（前後の音の大きさまで下げます）</translation>
        </message>
        <message>
            <source>For voices. In music, drums and other struck sounds are found too: turn this off, or select only the place.</source>
            <translation>声の録音に向いています。音楽では太鼓などの打つ音も見つかるので、オフにするか、直したい場所だけを選んでください。</translation>
        </message>
        <message>
            <source>Electric clicks longer than this are left alone.</source>
            <translation>これより長いクリックノイズには触れません。</translation>
        </message>
        <message>
            <source>Kind</source>
            <translation>種類</translation>
        </message>
        <message>
            <source>Reduce</source>
            <translation>抑える</translation>
        </message>
        <message>
            <source>Knock, clap</source>
            <translation>たたく音・拍手</translation>
        </message>
        <message>
            <source>Electric click</source>
            <translation>クリックノイズ</translation>
        </message>
        <message>
            <source>Nothing to remove. Raise the sensitivity to find fainter ones.</source>
            <translation>抑える場所はありません。感度を上げると、小さなものも見つかります。</translation>
        </message>
        <message>
            <source>%1 places will be reduced (red marks on the waveform).</source>
            <translation>%1 か所を抑えます（波形の赤い印）。</translation>
        </message>
    </context>
    <context>
        <name>tc::Dialogs</name>
        <message>
            <source>Cancel</source>
            <translation>キャンセル</translation>
        </message>
        <message>
            <source>About Tapecut</source>
            <translation>Tapecut について</translation>
        </message>
        <message>
            <source>Version %1</source>
            <translation>バージョン %1</translation>
        </message>
        <message>
            <source>&lt;p&gt;Two-channel audio editor (non-destructive).&lt;/p&gt;&lt;p&gt;%1&lt;br&gt;Published by %2&lt;br&gt;&lt;a href="https://apps.fhs.co.jp/tapecut/"&gt;apps.fhs.co.jp/tapecut&lt;/a&gt; · apps@fhs.fukuoka.jp&lt;/p&gt;&lt;p&gt;This program is free software under the GNU General Public License version 3. It comes with no warranty.&lt;/p&gt;&lt;p&gt;It uses Qt (LGPL-3.0), LAME (LGPL-2.0-or-later) for MP3 writing, minimp3 (CC0) for MP3 reading and libsamplerate (BSD-2-Clause) for sample-rate conversion. Their licences are in the “licenses” folder of the installation.&lt;/p&gt;</source>
            <translation>&lt;p&gt;2CH オーディオ編集ソフト（非破壊編集）&lt;/p&gt;&lt;p&gt;%1&lt;br&gt;発行元：%2&lt;br&gt;&lt;a href="https://apps.fhs.co.jp/tapecut/"&gt;apps.fhs.co.jp/tapecut&lt;/a&gt; · apps@fhs.fukuoka.jp&lt;/p&gt;&lt;p&gt;このプログラムは GNU 一般公衆利用許諾書 第 3 版のもとで配布するフリーソフトウェアです。保証はありません。&lt;/p&gt;&lt;p&gt;Qt（LGPL-3.0）、MP3 の書き出しに LAME（LGPL-2.0 以降）、MP3 の読み込みに minimp3（CC0）、サンプリング周波数の変換に libsamplerate（BSD-2-Clause）を使っています。各ライセンスはインストール先の「licenses」フォルダーにあります。&lt;/p&gt;</translation>
        </message>
        <message>
            <source>Close</source>
            <translation>閉じる</translation>
        </message>
        <message>
            <source>Licences</source>
            <translation>ライセンス</translation>
        </message>
    </context>
    <context>
        <name>tc::EffectsPanel</name>
        <message>
            <source>Channels</source>
            <translation>チャンネル</translation>
        </message>
        <message>
            <source>Noise reduction</source>
            <translation>ノイズ除去</translation>
        </message>
        <message>
            <source>Gate</source>
            <translation>ゲート</translation>
        </message>
        <message>
            <source>EQ</source>
            <translation>EQ</translation>
        </message>
        <message>
            <source>Compressor</source>
            <translation>コンプレッサー</translation>
        </message>
        <message>
            <source>Limiter / output</source>
            <translation>リミッター・出力</translation>
        </message>
        <message>
            <source>1CH: the two channels are made into one (see “How”). L / R polarity is applied before that.</source>
            <translation>1CH：2 つのチャンネルを 1 つにします（「1CH の作り方」を参照）。L・R の位相反転はその前にかかります。</translation>
        </message>
        <message>
            <source>Noise profile: learned</source>
            <translation>ノイズの特徴：学習済み</translation>
        </message>
        <message>
            <source>Noise profile: not learned yet. Select a part with only noise and press “Learn from selection”, or use “Find automatically”.</source>
            <translation>ノイズの特徴：まだ学習していません。ノイズだけの部分を選んで「選択範囲から学習」を押すか、「自動で探す」を使ってください。</translation>
        </message>
        <message>
            <source>Output</source>
            <translation>出力</translation>
        </message>
        <message>
            <source>2CH (stereo)</source>
            <translation>2CH（ステレオ）</translation>
        </message>
        <message>
            <source>1CH (mono)</source>
            <translation>1CH（モノラル）</translation>
        </message>
        <message>
            <source>How (1CH)</source>
            <translation>1CH の作り方</translation>
        </message>
        <message>
            <source>Mix L + R</source>
            <translation>L＋R を混ぜる</translation>
        </message>
        <message>
            <source>Left only</source>
            <translation>左（L）だけ</translation>
        </message>
        <message>
            <source>Right only</source>
            <translation>右（R）だけ</translation>
        </message>
        <message>
            <source>Polarity</source>
            <translation>位相反転</translation>
        </message>
        <message>
            <source>Invert L</source>
            <translation>L を反転</translation>
        </message>
        <message>
            <source>Turn the left channel's polarity around (phase 180°)</source>
            <translation>左チャンネルの位相を反転します（180°）</translation>
        </message>
        <message>
            <source>Invert R</source>
            <translation>R を反転</translation>
        </message>
        <message>
            <source>Turn the right channel's polarity around (phase 180°)</source>
            <translation>右チャンネルの位相を反転します（180°）</translation>
        </message>
        <message>
            <source>Invert 1CH</source>
            <translation>1CH を反転</translation>
        </message>
        <message>
            <source>Turn the 1CH output's polarity around (phase 180°)</source>
            <translation>1CH 出力の位相を反転します（180°）</translation>
        </message>
        <message>
            <source>1CH: how</source>
            <translation>1CH の作り方</translation>
        </message>
        <message>
            <source>Polarity L</source>
            <translation>L の位相反転</translation>
        </message>
        <message>
            <source>Polarity R</source>
            <translation>R の位相反転</translation>
        </message>
        <message>
            <source>Polarity 1CH</source>
            <translation>1CH の位相反転</translation>
        </message>
        <message>
            <source>Learn from selection</source>
            <translation>選択範囲から学習</translation>
        </message>
        <message>
            <source>Select a part where there is only the noise (no voice or music), then press this.</source>
            <translation>声や音楽がなく、ノイズだけの部分を選んでから押してください。</translation>
        </message>
        <message>
            <source>Find automatically</source>
            <translation>自動で探す</translation>
        </message>
        <message>
            <source>Uses the quietest parts of the whole program as the noise.</source>
            <translation>全体のうち、いちばん静かな部分をノイズとして使います。</translation>
        </message>
        <message>
            <source>Reduction</source>
            <translation>減らす量</translation>
        </message>
        <message>
            <source>Noise reduction amount</source>
            <translation>ノイズを減らす量</translation>
        </message>
        <message>
            <source>Sensitivity</source>
            <translation>感度</translation>
        </message>
        <message>
            <source>Noise reduction sensitivity</source>
            <translation>ノイズ除去の感度</translation>
        </message>
        <message>
            <source>Higher sensitivity removes more, but can make the sound “watery”. Listen while you adjust.</source>
            <translation>感度を上げるとよく取れますが、音が「水っぽく」なることがあります。聞きながら調整してください。</translation>
        </message>
        <message>
            <source>Noise reduction on/off</source>
            <translation>ノイズ除去のオン／オフ</translation>
        </message>
        <message>
            <source>Threshold</source>
            <translation>スレッショルド</translation>
        </message>
        <message>
            <source>Gate threshold</source>
            <translation>ゲートのスレッショルド</translation>
        </message>
        <message>
            <source>Gate range</source>
            <translation>ゲートの下げ幅</translation>
        </message>
        <message>
            <source>Attack</source>
            <translation>アタック</translation>
        </message>
        <message>
            <source>Gate attack</source>
            <translation>ゲートのアタック</translation>
        </message>
        <message>
            <source>Hold</source>
            <translation>ホールド</translation>
        </message>
        <message>
            <source>Gate hold</source>
            <translation>ゲートのホールド</translation>
        </message>
        <message>
            <source>Release</source>
            <translation>リリース</translation>
        </message>
        <message>
            <source>Gate release</source>
            <translation>ゲートのリリース</translation>
        </message>
        <message>
            <source>Sound below the threshold is lowered by the range. Useful between words or phrases.</source>
            <translation>スレッショルドより小さい音を下げ幅のぶん下げます。言葉や演奏の合間の雑音に向いています。</translation>
        </message>
        <message>
            <source>Gate on/off</source>
            <translation>ゲートのオン／オフ</translation>
        </message>
        <message>
            <source>Reset</source>
            <translation>リセット</translation>
        </message>
        <message>
            <source>High-pass</source>
            <translation>ハイパス</translation>
        </message>
        <message>
            <source>Low shelf</source>
            <translation>ローシェルフ</translation>
        </message>
        <message>
            <source>Peak</source>
            <translation>ピーク</translation>
        </message>
        <message>
            <source>High shelf</source>
            <translation>ハイシェルフ</translation>
        </message>
        <message>
            <source>Low-pass</source>
            <translation>ローパス</translation>
        </message>
        <message>
            <source>EQ band %1</source>
            <translation>EQ バンド %1</translation>
        </message>
        <message>
            <source>EQ on/off</source>
            <translation>EQ のオン／オフ</translation>
        </message>
        <message>
            <source>EQ reset</source>
            <translation>EQ のリセット</translation>
        </message>
        <message>
            <source>Compressor threshold</source>
            <translation>コンプレッサーのスレッショルド</translation>
        </message>
        <message>
            <source>Ratio</source>
            <translation>レシオ</translation>
        </message>
        <message>
            <source>Compressor ratio</source>
            <translation>コンプレッサーのレシオ</translation>
        </message>
        <message>
            <source>Compressor attack</source>
            <translation>コンプレッサーのアタック</translation>
        </message>
        <message>
            <source>Compressor release</source>
            <translation>コンプレッサーのリリース</translation>
        </message>
        <message>
            <source>Knee</source>
            <translation>ニー</translation>
        </message>
        <message>
            <source>Compressor knee</source>
            <translation>コンプレッサーのニー</translation>
        </message>
        <message>
            <source>Make-up</source>
            <translation>メイクアップ</translation>
        </message>
        <message>
            <source>Compressor make-up gain</source>
            <translation>コンプレッサーのメイクアップゲイン</translation>
        </message>
        <message>
            <source>Automatic make-up gain</source>
            <translation>メイクアップゲインを自動にする</translation>
        </message>
        <message>
            <source>Compressor on/off</source>
            <translation>コンプレッサーのオン／オフ</translation>
        </message>
        <message>
            <source>Master gain</source>
            <translation>マスターゲイン</translation>
        </message>
        <message>
            <source>Ceiling</source>
            <translation>上限</translation>
        </message>
        <message>
            <source>Limiter ceiling</source>
            <translation>リミッターの上限</translation>
        </message>
        <message>
            <source>Limiter release</source>
            <translation>リミッターのリリース</translation>
        </message>
        <message>
            <source>Limiter on/off</source>
            <translation>リミッターのオン／オフ</translation>
        </message>
        <message>
            <source>ON</source>
            <translation>ON</translation>
        </message>
        <message>
            <source>OPEN</source>
            <translation>開</translation>
        </message>
        <message>
            <source>CLOSED</source>
            <translation>閉</translation>
        </message>
        <message>
            <source>ATTEN</source>
            <translation>減衰</translation>
        </message>
        <message>
            <source>HPF</source>
            <translation>ハイパス</translation>
        </message>
        <message>
            <source>LO SHELF</source>
            <translation>低シェルフ</translation>
        </message>
        <message>
            <source>PEAK</source>
            <translation>ピーク</translation>
        </message>
        <message>
            <source>HI SHELF</source>
            <translation>高シェルフ</translation>
        </message>
        <message>
            <source>LPF</source>
            <translation>ローパス</translation>
        </message>
        <message>
            <source>Type of band %1</source>
            <translation>バンド %1 の種類</translation>
        </message>
        <message>
            <source>Freq</source>
            <translation>周波数</translation>
        </message>
        <message>
            <source>Gain</source>
            <translation>ゲイン</translation>
        </message>
        <message>
            <source>Slope</source>
            <translation>スロープ</translation>
        </message>
        <message>
            <source>AUTO</source>
            <translation>自動</translation>
        </message>
        <message>
            <source>Input level (across) and output level (up), in dB</source>
            <translation>入力レベル（横）と出力レベル（縦）、dB</translation>
        </message>
        <message>
            <source>Output / limiter</source>
            <translation>出力／リミッター</translation>
        </message>
        <message>
            <source>LIMITER</source>
            <translation>リミッター</translation>
        </message>
        <message>
            <source>GR dB</source>
            <translation>GR dB</translation>
        </message>
        <message>
            <source>RANGE</source>
            <translation>レンジ</translation>
        </message>
        <message>
            <source>Preset</source>
            <translation>プリセット</translation>
        </message>
        <message>
            <source>Choose a preset to use its effect settings. The audio is not changed; the settings apply to the whole program and can be undone (Ctrl+Z).</source>
            <translation>プリセットを選ぶと、そのエフェクトの設定になります。音声ファイルは変わりません。設定は全体にかかり、元に戻せます（Ctrl+Z）。</translation>
        </message>
        <message>
            <source>Save…</source>
            <translation>保存…</translation>
        </message>
        <message>
            <source>Keep the current effect settings as a preset</source>
            <translation>いまのエフェクトの設定をプリセットとして保存</translation>
        </message>
        <message>
            <source>Rename, delete, share presets</source>
            <translation>プリセットの名前の変更・削除・受け渡し</translation>
        </message>
        <message>
            <source>(no presets yet)</source>
            <translation>（プリセットはまだありません）</translation>
        </message>
        <message>
            <source>Choose a preset…</source>
            <translation>プリセットを選ぶ…</translation>
        </message>
        <message>
            <source>The preset “%1” could not be read.</source>
            <translation>プリセット「%1」を読めませんでした。</translation>
        </message>
        <message>
            <source>Preset “%1”</source>
            <translation>プリセット「%1」</translation>
        </message>
        <message>
            <source>Preset “%1” is in use.</source>
            <translation>プリセット「%1」にしました。</translation>
        </message>
        <message>
            <source>Noise reduction needs the noise of this recording: select a part with only noise and press “Learn from selection”.</source>
            <translation>ノイズ除去には、この録音のノイズが必要です。ノイズだけの部分を選んで「選択範囲から学習」を押してください。</translation>
        </message>
        <message>
            <source>Save preset</source>
            <translation>プリセットの保存</translation>
        </message>
        <message>
            <source>Name</source>
            <translation>名前</translation>
        </message>
        <message>
            <source>Include the learned noise (for recordings made in the same place with the same microphones)</source>
            <translation>学習したノイズも保存する（同じ場所・同じマイクで録音するとき）</translation>
        </message>
        <message>
            <source>Everything on the effect tabs is kept: channels, noise reduction, gate, EQ, compressor, master gain and limiter.</source>
            <translation>エフェクトのタブの設定（チャンネル・ノイズ除去・ゲート・EQ・コンプレッサー・マスターゲイン・リミッター）をすべて保存します。</translation>
        </message>
        <message>
            <source>Use a name without \ / : * ? " &lt; &gt; |.</source>
            <translation>\ / : * ? " &lt; &gt; | を含まない名前にしてください。</translation>
        </message>
        <message>
            <source>A preset “%1” is already there. Replace it?</source>
            <translation>プリセット「%1」はもうあります。置き換えますか？</translation>
        </message>
        <message>
            <source>The preset could not be saved: %1</source>
            <translation>プリセットを保存できませんでした：%1</translation>
        </message>
        <message>
            <source>Saved the preset “%1”.</source>
            <translation>プリセット「%1」を保存しました。</translation>
        </message>
        <message>
            <source>Rename “%1”…</source>
            <translation>「%1」の名前を変更…</translation>
        </message>
        <message>
            <source>Rename the preset…</source>
            <translation>プリセットの名前を変更…</translation>
        </message>
        <message>
            <source>Delete “%1”…</source>
            <translation>「%1」を削除…</translation>
        </message>
        <message>
            <source>Delete the preset…</source>
            <translation>プリセットを削除…</translation>
        </message>
        <message>
            <source>Save “%1” as a file…</source>
            <translation>「%1」をファイルとして保存…</translation>
        </message>
        <message>
            <source>Save the preset as a file…</source>
            <translation>プリセットをファイルとして保存…</translation>
        </message>
        <message>
            <source>Add a preset from a file…</source>
            <translation>ファイルからプリセットを追加…</translation>
        </message>
        <message>
            <source>Open the presets folder</source>
            <translation>プリセットのフォルダーを開く</translation>
        </message>
        <message>
            <source>Tapecut presets (*%1)</source>
            <translation>Tapecut のプリセット (*%1)</translation>
        </message>
        <message>
            <source>Rename preset</source>
            <translation>プリセットの名前の変更</translation>
        </message>
        <message>
            <source>New name:</source>
            <translation>新しい名前：</translation>
        </message>
        <message>
            <source>This name cannot be used, or a preset with this name is already there.</source>
            <translation>この名前は使えないか、同じ名前のプリセットがもうあります。</translation>
        </message>
        <message>
            <source>Delete preset</source>
            <translation>プリセットの削除</translation>
        </message>
        <message>
            <source>Delete the preset “%1”?</source>
            <translation>プリセット「%1」を削除しますか？</translation>
        </message>
        <message>
            <source>Save preset as a file</source>
            <translation>プリセットをファイルとして保存</translation>
        </message>
        <message>
            <source>The file could not be written.</source>
            <translation>ファイルを書き込めませんでした。</translation>
        </message>
        <message>
            <source>Add a preset from a file</source>
            <translation>ファイルからプリセットを追加</translation>
        </message>
        <message>
            <source>This is not a Tapecut preset.</source>
            <translation>Tapecut のプリセットではありません。</translation>
        </message>
        <message>
            <source>De-esser</source>
            <translation>ディエッサー</translation>
        </message>
        <message>
            <source>Frequency</source>
            <translation>周波数</translation>
        </message>
        <message>
            <source>De-esser on/off</source>
            <translation>ディエッサー オン・オフ</translation>
        </message>
        <message>
            <source>LISTEN</source>
            <translation>LISTEN</translation>
        </message>
        <message>
            <source>De-esser: listen to the band</source>
            <translation>ディエッサー：帯域を聞く</translation>
        </message>
        <message>
            <source>Hear only the band the de-esser works on, to find the frequency of the “s” sounds</source>
            <translation>ディエッサーが抑える帯域だけを聞いて、「さ行」の周波数を探します</translation>
        </message>
        <message>
            <source>De-esser frequency</source>
            <translation>ディエッサーの周波数</translation>
        </message>
        <message>
            <source>De-esser threshold</source>
            <translation>ディエッサーのスレッショルド</translation>
        </message>
        <message>
            <source>De-esser range</source>
            <translation>ディエッサーのレンジ</translation>
        </message>
        <message>
            <source>Lowers only the high band (from the frequency up) while the “s”, “sh” and “ts” sounds are loud; the rest of the voice stays as it is. Turn on LISTEN to hear the band and find the frequency (about 5–8 kHz for most voices), then lower the threshold until the “s” sounds soften.</source>
            <translation>「さ・し・す・せ・そ」「しゃ」「つ」などが大きいときだけ、高い帯域（周波数から上）を下げます。声のほかの部分はそのままです。LISTEN を点けて帯域を聞き、周波数（多くの声で 5〜8 kHz）を合わせてから、「さ行」がやわらぐまでスレッショルドを下げます。</translation>
        </message>
        <message>
            <source>Dither removal</source>
            <translation>ディザー除去</translation>
        </message>
        <message>
            <source>Dither removal on/off</source>
            <translation>ディザー除去 オン・オフ</translation>
        </message>
        <message>
            <source>Dither removal threshold</source>
            <translation>ディザー除去のスレッショルド</translation>
        </message>
        <message>
            <source>SILENCE</source>
            <translation>無音</translation>
        </message>
        <message>
            <source>Lit while the output is made true digital silence</source>
            <translation>出力を本当のデジタル無音にしているあいだ点きます</translation>
        </message>
        <message>
            <source>The limiter looks 1.5 ms ahead, so peaks never go above the ceiling. The master gain is applied before it. Dither removal comes last: where only dither or the last bits of noise remain, the output becomes true digital silence (and export adds no dither there).</source>
            <translation>リミッターは 1.5 ms 先を見るので、ピークが上限を超えることはありません。マスターゲインはその前にかかります。ディザー除去はいちばん最後で、ディザーや最後の数ビットのノイズしか残っていないところを、本当のデジタル無音にします（書き出しでもそこにはディザーを加えません）。</translation>
        </message>
        <message>
            <source>L level</source>
            <translation>L レベル</translation>
        </message>
        <message>
            <source>Level of L</source>
            <translation>L のレベル</translation>
        </message>
        <message>
            <source>R level</source>
            <translation>R レベル</translation>
        </message>
        <message>
            <source>Level of R</source>
            <translation>R のレベル</translation>
        </message>
        <message>
            <source>Raises or lowers this channel alone, to even out L and R (Shift: fine, double-click: 0 dB)</source>
            <translation>このチャンネルだけを上げ下げして、L と R の音量差をそろえます（Shift：細かく、ダブルクリック：0 dB）</translation>
        </message>
        <message>
            <source>2CH: L and R are each heard where their pan points (usually L left, R right). The buttons turn a channel's polarity around.</source>
            <translation>2CH：L と R は、それぞれのパンの位置から聞こえます（ふつうは L が左、R が右）。ボタンでチャンネルごとに位相を反転できます。</translation>
        </message>
        <message>
            <source>L pan</source>
            <translation>L パン</translation>
        </message>
        <message>
            <source>Pan of L</source>
            <translation>L のパン</translation>
        </message>
        <message>
            <source>R pan</source>
            <translation>R パン</translation>
        </message>
        <message>
            <source>Pan of R</source>
            <translation>R のパン</translation>
        </message>
        <message>
            <source>Where this channel is heard, on its own: L100 left, C centre, R100 right. Double-click: back to its own side. Right-click: type −100 to 100. In 1CH both are in the centre.</source>
            <translation>このチャンネルだけの聞こえる位置：L100 が左、C が中央、R100 が右。ダブルクリックで初期値に戻ります。右クリックで −100〜100 の数値を入力できます。1CH のときはどちらも中央です。</translation>
        </message>
    </context>
    <context>
        <name>tc::EqGraph</name>
        <message>
            <source>Drag a point to change the frequency and gain; use the wheel over a point to change its width (Q).</source>
            <translation>点をドラッグすると周波数とゲインが、点の上でホイールを回すと幅（Q）が変わります。</translation>
        </message>
    </context>
    <context>
        <name>tc::ExportDialog</name>
        <message>
            <source>Export</source>
            <translation>書き出し</translation>
        </message>
        <message>
            <source>Range</source>
            <translation>範囲</translation>
        </message>
        <message>
            <source>Whole program (%1)</source>
            <translation>全体（%1）</translation>
        </message>
        <message>
            <source>Selection only</source>
            <translation>選択範囲だけ</translation>
        </message>
        <message>
            <source>File</source>
            <translation>ファイル</translation>
        </message>
        <message>
            <source>Browse…</source>
            <translation>参照…</translation>
        </message>
        <message>
            <source>Folder</source>
            <translation>フォルダー</translation>
        </message>
        <message>
            <source>Name</source>
            <translation>名前</translation>
        </message>
        <message>
            <source>Formats (several can be written at once)</source>
            <translation>形式（複数を同時に書き出せます）</translation>
        </message>
        <message>
            <source>Dither (when reducing to 16 or 24 bit)</source>
            <translation>ディザー（16・24 ビットにするとき）</translation>
        </message>
        <message>
            <source>Sample rate</source>
            <translation>サンプリング周波数</translation>
        </message>
        <message>
            <source>Bit depth</source>
            <translation>ビット数</translation>
        </message>
        <message>
            <source>Constant bit rate</source>
            <translation>固定ビットレート</translation>
        </message>
        <message>
            <source>Variable bit rate</source>
            <translation>可変ビットレート</translation>
        </message>
        <message>
            <source>V0 (best)</source>
            <translation>V0（最高音質）</translation>
        </message>
        <message>
            <source>V9 (smallest)</source>
            <translation>V9（最小サイズ）</translation>
        </message>
        <message>
            <source>MP3 is written at %1 (MP3 has no 96 / 192 kHz); the program is converted when needed. %2</source>
            <translation>MP3 は %1 で書き出します（MP3 に 96・192 kHz はありません）。必要なら変換します。%2</translation>
        </message>
        <message>
            <source>1CH project: mono MP3.</source>
            <translation>1CH のプロジェクトなのでモノラルの MP3 です。</translation>
        </message>
        <message>
            <source>2CH project: joint stereo MP3.</source>
            <translation>2CH のプロジェクトなのでジョイントステレオの MP3 です。</translation>
        </message>
        <message>
            <source>Channels: %1CH (as set in the project). Fast export uses %2 CPU threads; all formats are written in one pass.</source>
            <translation>チャンネル：%1CH（プロジェクトの設定どおり）。高速書き出しは CPU の %2 スレッドを使い、すべての形式を一度に書き出します。</translation>
        </message>
        <message>
            <source>Choose a folder that exists and enter a file name.</source>
            <translation>あるフォルダーを選び、ファイル名を入れてください。</translation>
        </message>
        <message>
            <source>Choose at least one format.</source>
            <translation>形式を 1 つ以上選んでください。</translation>
        </message>
        <message>
            <source>These files exist already. Replace them?

%1</source>
            <translation>次のファイルはすでにあります。置き換えますか？

%1</translation>
        </message>
        <message>
            <source>Export L and R as two mono files</source>
            <translation>L と R を別々のモノラルファイルに書き出す</translation>
        </message>
        <message>
            <source>Two files of 1CH each: “%1_L” (left) and “%1_R” (right), with the effects as you hear them.</source>
            <translation>1CH のファイルを 2 つ書き出します：「%1_L」（左）と「%1_R」（右）。エフェクトは聞こえているとおりにかかります。</translation>
        </message>
        <message>
            <source>Each file is a mono MP3.</source>
            <translation>それぞれモノラルの MP3 です。</translation>
        </message>
    </context>
    <context>
        <name>tc::FileWriterBase</name>
        <message>
            <source>The file cannot be written: %1</source>
            <translation>ファイルを書き込めません：%1</translation>
        </message>
        <message>
            <source>Writing failed: %1</source>
            <translation>書き込みに失敗しました：%1</translation>
        </message>
    </context>
    <context>
        <name>tc::GainDialog</name>
        <message>
            <source>Clip gain</source>
            <translation>クリップのゲイン</translation>
        </message>
        <message>
            <source>Raise or lower the selected range by:</source>
            <translation>選択範囲の音量を上げ下げする量：</translation>
        </message>
        <message>
            <source>Apply</source>
            <translation>適用</translation>
        </message>
    </context>
    <context>
        <name>tc::Help</name>
        <message>
            <source>Level meters</source>
            <translation>レベルメーター</translation>
        </message>
        <message>
            <source>Editing the waveform</source>
            <translation>波形の編集</translation>
        </message>
        <message>
            <source>Joins at cuts</source>
            <translation>つなぎ目の処理</translation>
        </message>
        <message>
            <source>Channels and polarity</source>
            <translation>チャンネルと位相反転</translation>
        </message>
        <message>
            <source>Noise reduction</source>
            <translation>ノイズ除去</translation>
        </message>
        <message>
            <source>Gate</source>
            <translation>ゲート</translation>
        </message>
        <message>
            <source>EQ</source>
            <translation>EQ</translation>
        </message>
        <message>
            <source>Compressor</source>
            <translation>コンプレッサー</translation>
        </message>
        <message>
            <source>Output and limiter</source>
            <translation>出力とリミッター</translation>
        </message>
        <message>
            <source>Export</source>
            <translation>書き出し</translation>
        </message>
        <message>
            <source>Getting started</source>
            <translation>はじめに</translation>
        </message>
        <message>
            <source>Close</source>
            <translation>閉じる</translation>
        </message>
        <message>
            <source>How to use: %1</source>
            <translation>使い方：%1</translation>
        </message>
        <message>
            <source>Markers</source>
            <translation>マーカー</translation>
        </message>
        <message>
            <source>Media explorer</source>
            <translation>メディアエクスプローラー</translation>
        </message>
        <message>
            <source>Effect presets</source>
            <translation>エフェクトのプリセット</translation>
        </message>
        <message>
            <source>De-esser</source>
            <translation>ディエッサー</translation>
        </message>
        <message>
            <source>Reducing momentary peaks</source>
            <translation>瞬間的ピークリダクションの使い方</translation>
        </message>
    </context>
    <context>
        <name>tc::ImportCheckDialog</name>
        <message>
            <source>%1 is not a project rate: it is converted to %2 (high quality).</source>
            <translation>%1 はプロジェクトで使えない周波数なので、%2 に変換します（高品質）。</translation>
        </message>
        <message>
            <source>The sample rate is converted from %1 to %2 (high quality).</source>
            <translation>サンプリング周波数を %1 から %2 に変換します（高品質）。</translation>
        </message>
        <message>
            <source>MP3 is compressed: it is decoded to 32-bit float. Its quality does not get better than the MP3.</source>
            <translation>MP3 は圧縮音声です。32 ビット浮動小数に展開しますが、音質は元の MP3 より良くはなりません。</translation>
        </message>
        <message>
            <source>The file has more resolution (%1) than the project's export format (%2). Choose a higher bit depth when exporting to keep it.</source>
            <translation>ファイル（%1）のほうがプロジェクトの書き出し形式（%2）より細かい音です。生かすには書き出しで大きいビット数を選んでください。</translation>
        </message>
        <message>
            <source>%1-bit float</source>
            <translation>%1 ビット浮動小数</translation>
        </message>
        <message>
            <source>%1-bit material in a %2 project: it is not made better, only stored with more bits.</source>
            <translation>%1 ビットの素材を %2 のプロジェクトに入れます。音質は良くならず、ビット数が増えるだけです。</translation>
        </message>
        <message>
            <source>Mono file: the same sound goes to L and R.</source>
            <translation>モノラルのファイルです。L と R に同じ音が入ります。</translation>
        </message>
        <message>
            <source>Stereo file in a 1CH project: it is made 1CH as set in Channels (L + R mix, L or R).</source>
            <translation>1CH のプロジェクトにステレオを入れます。「チャンネル」の設定（L＋R・L・R）で 1CH になります。</translation>
        </message>
        <message>
            <source>The file has %1 channels: only the first two are used.</source>
            <translation>このファイルは %1 チャンネルです。最初の 2 つだけを使います。</translation>
        </message>
        <message>
            <source>Same format as the project: imported as it is.</source>
            <translation>プロジェクトと同じ形式です。そのまま取り込みます。</translation>
        </message>
        <message>
            <source>Import</source>
            <translation>取り込み</translation>
        </message>
        <message>
            <source>Check the files before importing</source>
            <translation>取り込む前にファイルを確認してください</translation>
        </message>
        <message>
            <source>Project: %1</source>
            <translation>プロジェクト：%1</translation>
        </message>
        <message>
            <source>File</source>
            <translation>ファイル</translation>
        </message>
        <message>
            <source>Format</source>
            <translation>形式</translation>
        </message>
        <message>
            <source>What happens</source>
            <translation>どうなるか</translation>
        </message>
        <message>
            <source>Where</source>
            <translation>入れる場所</translation>
        </message>
        <message>
            <source>At the end</source>
            <translation>最後に</translation>
        </message>
        <message>
            <source>At the cursor</source>
            <translation>カーソルの位置に</translation>
        </message>
        <message>
            <source>Replace the selection</source>
            <translation>選択範囲と置き換え</translation>
        </message>
        <message>
            <source>Do not ask when a file has the same format as the project</source>
            <translation>プロジェクトと同じ形式なら確認しない</translation>
        </message>
        <message>
            <source>%1-bit</source>
            <translation>%1 ビット</translation>
        </message>
    </context>
    <context>
        <name>tc::Knob</name>
        <message>
            <source>Drag up or down (hold Shift for fine steps), or use the wheel. Double-click: back to the default. Right-click: type a value.</source>
            <translation>上下にドラッグ（Shift で細かく）、またはホイールで回します。ダブルクリックで初期値、右クリックで数値を入力。</translation>
        </message>
        <message>
            <source>Type a value…</source>
            <translation>数値を入力…</translation>
        </message>
        <message>
            <source>Back to %1</source>
            <translation>%1 に戻す</translation>
        </message>
    </context>
    <context>
        <name>tc::MainWindow</name>
        <message>
            <source>OUTPUT</source>
            <translation>OUTPUT</translation>
        </message>
        <message>
            <source>Start with File &gt; New project, or drop audio files here.</source>
            <translation>「ファイル」&gt;「新しいプロジェクト」で始めるか、音声ファイルをここにドロップしてください。</translation>
        </message>
        <message>
            <source>New project…</source>
            <translation>新しいプロジェクト…</translation>
        </message>
        <message>
            <source>Open project…</source>
            <translation>プロジェクトを開く…</translation>
        </message>
        <message>
            <source>Save project</source>
            <translation>プロジェクトを保存</translation>
        </message>
        <message>
            <source>Save project as…</source>
            <translation>名前を付けてプロジェクトを保存…</translation>
        </message>
        <message>
            <source>Import audio…</source>
            <translation>音声を取り込む…</translation>
        </message>
        <message>
            <source>Export…</source>
            <translation>書き出し…</translation>
        </message>
        <message>
            <source>Exit</source>
            <translation>終了</translation>
        </message>
        <message>
            <source>Undo</source>
            <translation>元に戻す</translation>
        </message>
        <message>
            <source>Redo</source>
            <translation>やり直す</translation>
        </message>
        <message>
            <source>Cut</source>
            <translation>切り取り</translation>
        </message>
        <message>
            <source>Copy</source>
            <translation>コピー</translation>
        </message>
        <message>
            <source>Paste</source>
            <translation>貼り付け</translation>
        </message>
        <message>
            <source>Delete</source>
            <translation>削除</translation>
        </message>
        <message>
            <source>Make silent</source>
            <translation>無音にする</translation>
        </message>
        <message>
            <source>Keep only the selection</source>
            <translation>選択範囲だけ残す</translation>
        </message>
        <message>
            <source>Split at the cursor</source>
            <translation>カーソルの位置で分割</translation>
        </message>
        <message>
            <source>Select all</source>
            <translation>すべて選択</translation>
        </message>
        <message>
            <source>Select none</source>
            <translation>選択を解除</translation>
        </message>
        <message>
            <source>Fade in</source>
            <translation>フェードイン</translation>
        </message>
        <message>
            <source>Fade out</source>
            <translation>フェードアウト</translation>
        </message>
        <message>
            <source>Remove fades in the selection</source>
            <translation>選択範囲のフェードを消す</translation>
        </message>
        <message>
            <source>Crossfade at the cut nearest the cursor</source>
            <translation>カーソルにいちばん近いつなぎ目をクロスフェード</translation>
        </message>
        <message>
            <source>Clip gain…</source>
            <translation>クリップのゲイン…</translation>
        </message>
        <message>
            <source>Zoom in</source>
            <translation>拡大</translation>
        </message>
        <message>
            <source>Zoom out</source>
            <translation>縮小</translation>
        </message>
        <message>
            <source>Whole program</source>
            <translation>全体を表示</translation>
        </message>
        <message>
            <source>Zoom to the selection</source>
            <translation>選択範囲を拡大</translation>
        </message>
        <message>
            <source>Play / stop</source>
            <translation>再生／停止</translation>
        </message>
        <message>
            <source>Loop the selection</source>
            <translation>選択範囲をくり返す</translation>
        </message>
        <message>
            <source>Go to the start</source>
            <translation>先頭へ</translation>
        </message>
        <message>
            <source>Go to the end</source>
            <translation>最後へ</translation>
        </message>
        <message>
            <source>2CH (stereo)</source>
            <translation>2CH（ステレオ）</translation>
        </message>
        <message>
            <source>1CH: mix L + R</source>
            <translation>1CH：L＋R を混ぜる</translation>
        </message>
        <message>
            <source>1CH: left only</source>
            <translation>1CH：左（L）だけ</translation>
        </message>
        <message>
            <source>1CH: right only</source>
            <translation>1CH：右（R）だけ</translation>
        </message>
        <message>
            <source>Invert polarity of L</source>
            <translation>L の位相を反転</translation>
        </message>
        <message>
            <source>Invert polarity of R</source>
            <translation>R の位相を反転</translation>
        </message>
        <message>
            <source>Invert polarity of 1CH</source>
            <translation>1CH の位相を反転</translation>
        </message>
        <message>
            <source>Learn noise from the selection</source>
            <translation>選択範囲からノイズを学習</translation>
        </message>
        <message>
            <source>Find the noise automatically</source>
            <translation>ノイズを自動で探す</translation>
        </message>
        <message>
            <source>Settings…</source>
            <translation>設定…</translation>
        </message>
        <message>
            <source>About Tapecut</source>
            <translation>Tapecut について</translation>
        </message>
        <message>
            <source>Keyboard shortcuts</source>
            <translation>キーボードショートカット</translation>
        </message>
        <message>
            <source>&amp;File</source>
            <translation>ファイル(&amp;F)</translation>
        </message>
        <message>
            <source>Recent projects</source>
            <translation>最近使ったプロジェクト</translation>
        </message>
        <message>
            <source>&amp;Edit</source>
            <translation>編集(&amp;E)</translation>
        </message>
        <message>
            <source>&amp;View</source>
            <translation>表示(&amp;V)</translation>
        </message>
        <message>
            <source>Look</source>
            <translation>表示の色</translation>
        </message>
        <message>
            <source>Same as Windows</source>
            <translation>Windows に合わせる</translation>
        </message>
        <message>
            <source>Dark</source>
            <translation>ダーク</translation>
        </message>
        <message>
            <source>Light</source>
            <translation>ライト</translation>
        </message>
        <message>
            <source>&amp;Playback</source>
            <translation>再生(&amp;P)</translation>
        </message>
        <message>
            <source>&amp;Channels</source>
            <translation>チャンネル(&amp;C)</translation>
        </message>
        <message>
            <source>Bit depth for export</source>
            <translation>書き出しのビット数</translation>
        </message>
        <message>
            <source>E&amp;ffects</source>
            <translation>エフェクト(&amp;F)</translation>
        </message>
        <message>
            <source>Channels</source>
            <translation>チャンネル</translation>
        </message>
        <message>
            <source>Noise reduction</source>
            <translation>ノイズ除去</translation>
        </message>
        <message>
            <source>Gate</source>
            <translation>ゲート</translation>
        </message>
        <message>
            <source>EQ</source>
            <translation>EQ</translation>
        </message>
        <message>
            <source>Compressor</source>
            <translation>コンプレッサー</translation>
        </message>
        <message>
            <source>Limiter / output</source>
            <translation>リミッター・出力</translation>
        </message>
        <message>
            <source>&amp;Tools</source>
            <translation>ツール(&amp;T)</translation>
        </message>
        <message>
            <source>&amp;Help</source>
            <translation>ヘルプ(&amp;H)</translation>
        </message>
        <message>
            <source>At a cut</source>
            <translation>つなぎ目</translation>
        </message>
        <message>
            <source>Hard cut</source>
            <translation>そのまま</translation>
        </message>
        <message>
            <source>Crossfade</source>
            <translation>クロスフェード</translation>
        </message>
        <message>
            <source>Fade out / in</source>
            <translation>FO／FI</translation>
        </message>
        <message>
            <source>What is done at the join when a range is deleted or pasted</source>
            <translation>範囲を削除したり貼り付けたりしたときに、つなぎ目にかける処理</translation>
        </message>
        <message>
            <source>Project format (sample rate · bit depth for export · channels)</source>
            <translation>プロジェクトの形式（サンプリング周波数・書き出しのビット数・チャンネル）</translation>
        </message>
        <message>
            <source>Untitled</source>
            <translation>無題</translation>
        </message>
        <message>
            <source>Undo %1</source>
            <translation>元に戻す：%1</translation>
        </message>
        <message>
            <source>Redo %1</source>
            <translation>やり直す：%1</translation>
        </message>
        <message>
            <source>Selection %1 – %2  (%3)</source>
            <translation>選択 %1 – %2 （%3）</translation>
        </message>
        <message>
            <source>Length %1</source>
            <translation>長さ %1</translation>
        </message>
        <message>
            <source>Save the changes to the project?</source>
            <translation>プロジェクトの変更を保存しますか？</translation>
        </message>
        <message>
            <source>New project: %1. Import audio with Ctrl+I or drop files.</source>
            <translation>新しいプロジェクト：%1。Ctrl+I で取り込むか、ファイルをドロップしてください。</translation>
        </message>
        <message>
            <source>Open project</source>
            <translation>プロジェクトを開く</translation>
        </message>
        <message>
            <source>Tapecut projects (*.tapecut)</source>
            <translation>Tapecut プロジェクト (*.tapecut)</translation>
        </message>
        <message>
            <source>This file was not found:
%1

Look for it?</source>
            <translation>次のファイルが見つかりません：
%1

探しますか？</translation>
        </message>
        <message>
            <source>Some audio files could not be loaded. Their clips are shown in red and play as silence.

%1</source>
            <translation>読み込めなかった音声ファイルがあります。そのクリップは赤で表示され、無音で再生されます。

%1</translation>
        </message>
        <message>
            <source>Opened %1</source>
            <translation>%1 を開きました</translation>
        </message>
        <message>
            <source>Saved %1</source>
            <translation>%1 を保存しました</translation>
        </message>
        <message>
            <source>Saved %1. The project refers to the original audio files; keep them.</source>
            <translation>%1 を保存しました。プロジェクトは元の音声ファイルを参照しています。元のファイルは消さないでください。</translation>
        </message>
        <message>
            <source>Import audio</source>
            <translation>音声を取り込む</translation>
        </message>
        <message>
            <source>Import</source>
            <translation>取り込み</translation>
        </message>
        <message>
            <source>A project is made for “%1” (%2). The format follows the file; change it if needed.</source>
            <translation>「%1」（%2）のプロジェクトを作ります。形式はファイルに合わせています。必要なら変えてください。</translation>
        </message>
        <message>
            <source>Imported %1</source>
            <translation>%1 を取り込みました</translation>
        </message>
        <message>
            <source>Some files could not be imported:

%1</source>
            <translation>取り込めなかったファイルがあります：

%1</translation>
        </message>
        <message>
            <source>Exporting…</source>
            <translation>書き出し中…</translation>
        </message>
        <message>
            <source>Export</source>
            <translation>書き出し</translation>
        </message>
        <message>
            <source>Export cancelled.</source>
            <translation>書き出しを中止しました。</translation>
        </message>
        <message>
            <source>Export failed.</source>
            <translation>書き出しに失敗しました。</translation>
        </message>
        <message>
            <source>Exported %1 (%2) in %3 s — %4 × real time. Highest peak %5 dBFS.</source>
            <translation>%1（%2）を %3 秒で書き出しました（実時間の %4 倍）。最大ピーク %5 dBFS。</translation>
        </message>
        <message>
            <source>Open the folder</source>
            <translation>フォルダーを開く</translation>
        </message>
        <message>
            <source>Settings</source>
            <translation>設定</translation>
        </message>
        <message>
            <source>The language changes the next time Tapecut starts.</source>
            <translation>言語は Tapecut を次に起動したときに変わります。</translation>
        </message>
        <message>
            <source>Copied %1</source>
            <translation>%1 をコピーしました</translation>
        </message>
        <message>
            <source>Split</source>
            <translation>分割</translation>
        </message>
        <message>
            <source>Split at %1</source>
            <translation>%1 で分割しました</translation>
        </message>
        <message>
            <source>Select a range for the fade-in, or put the cursor where the fade-in should end.</source>
            <translation>フェードインする範囲を選ぶか、フェードインを終える位置にカーソルを置いてください。</translation>
        </message>
        <message>
            <source>Fade-in %1 (%2)</source>
            <translation>フェードイン %1（%2）</translation>
        </message>
        <message>
            <source>Select a range for the fade-out, or put the cursor where the fade-out should start.</source>
            <translation>フェードアウトする範囲を選ぶか、フェードアウトを始める位置にカーソルを置いてください。</translation>
        </message>
        <message>
            <source>Fade-out %1 (%2)</source>
            <translation>フェードアウト %1（%2）</translation>
        </message>
        <message>
            <source>Remove fades</source>
            <translation>フェードを消す</translation>
        </message>
        <message>
            <source>There is no cut to crossfade yet.</source>
            <translation>クロスフェードするつなぎ目がまだありません。</translation>
        </message>
        <message>
            <source>Remove crossfade</source>
            <translation>クロスフェードを消す</translation>
        </message>
        <message>
            <source>Crossfade removed at %1</source>
            <translation>%1 のクロスフェードを消しました</translation>
        </message>
        <message>
            <source>Crossfade %1 ms at %2</source>
            <translation>%2 に %1 ms のクロスフェードを付けました</translation>
        </message>
        <message>
            <source>Clip gain</source>
            <translation>クリップのゲイン</translation>
        </message>
        <message>
            <source>The range is silent.</source>
            <translation>この範囲は無音です。</translation>
        </message>
        <message>
            <source>Normalize</source>
            <translation>ノーマライズ</translation>
        </message>
        <message>
            <source>Normalized: %1%2 dB (the peak before the effects is now −1 dBFS)</source>
            <translation>ノーマライズしました：%1%2 dB（エフェクト前のピークが −1 dBFS になりました）</translation>
        </message>
        <message>
            <source>Select a part with only the noise (at least %1 ms), then learn again.</source>
            <translation>ノイズだけの部分（%1 ms 以上）を選んでから、もう一度学習してください。</translation>
        </message>
        <message>
            <source>No noise could be found (the audio may be completely silent).</source>
            <translation>ノイズが見つかりませんでした（完全な無音かもしれません）。</translation>
        </message>
        <message>
            <source>Learn noise</source>
            <translation>ノイズを学習</translation>
        </message>
        <message>
            <source>Find noise automatically</source>
            <translation>ノイズを自動で探す</translation>
        </message>
        <message>
            <source>Noise learned. Noise reduction is on — play to listen, and adjust the reduction.</source>
            <translation>ノイズを学習し、ノイズ除去をオンにしました。再生して聞きながら、減らす量を調整してください。</translation>
        </message>
        <message>
            <source>1CH (mono)</source>
            <translation>1CH（モノラル）</translation>
        </message>
        <message>
            <source>Polarity L</source>
            <translation>L の位相反転</translation>
        </message>
        <message>
            <source>Polarity R</source>
            <translation>R の位相反転</translation>
        </message>
        <message>
            <source>Polarity 1CH</source>
            <translation>1CH の位相反転</translation>
        </message>
        <message>
            <source>Playback</source>
            <translation>再生</translation>
        </message>
        <message>
            <source>Fade curve</source>
            <translation>フェードのカーブ</translation>
        </message>
        <message>
            <source>Fade-in curve of this clip</source>
            <translation>このクリップのフェードインのカーブ</translation>
        </message>
        <message>
            <source>Fade-out curve of this clip</source>
            <translation>このクリップのフェードアウトのカーブ</translation>
        </message>
        <message>
            <source>Getting started</source>
            <translation>はじめに</translation>
        </message>
        <message>
            <source>Play from the start of the selection again</source>
            <translation>選択範囲の始めからもう一度再生</translation>
        </message>
        <message>
            <source>Play from the cursor to the end</source>
            <translation>カーソルから最後まで再生</translation>
        </message>
        <message>
            <source>Play around the cursor (2 s before and after)</source>
            <translation>カーソルの前後を再生（前後 2 秒）</translation>
        </message>
        <message>
            <source>Go to the start of the selection</source>
            <translation>選択範囲の始めへ</translation>
        </message>
        <message>
            <source>Go to the end of the selection</source>
            <translation>選択範囲の終わりへ</translation>
        </message>
        <message>
            <source>Select to the start</source>
            <translation>先頭まで選択</translation>
        </message>
        <message>
            <source>Select to the end</source>
            <translation>最後まで選択</translation>
        </message>
        <message>
            <source>Back 1 second</source>
            <translation>1 秒戻る</translation>
        </message>
        <message>
            <source>Forward 1 second</source>
            <translation>1 秒進む</translation>
        </message>
        <message>
            <source>Back 10 ms</source>
            <translation>10 ms 戻る</translation>
        </message>
        <message>
            <source>Forward 10 ms</source>
            <translation>10 ms 進む</translation>
        </message>
        <message>
            <source>Previous cut</source>
            <translation>前のつなぎ目</translation>
        </message>
        <message>
            <source>Next cut</source>
            <translation>次のつなぎ目</translation>
        </message>
        <message>
            <source>Extend the selection back 1 second</source>
            <translation>選択範囲を 1 秒前へ広げる</translation>
        </message>
        <message>
            <source>Extend the selection forward 1 second</source>
            <translation>選択範囲を 1 秒後ろへ広げる</translation>
        </message>
        <message>
            <source>Extend the selection to the previous cut</source>
            <translation>選択範囲を前のつなぎ目まで広げる</translation>
        </message>
        <message>
            <source>Extend the selection to the next cut</source>
            <translation>選択範囲を次のつなぎ目まで広げる</translation>
        </message>
        <message>
            <source>Selection starts here (in point)</source>
            <translation>ここから選択を始める（開始点）</translation>
        </message>
        <message>
            <source>Selection ends here (out point)</source>
            <translation>ここで選択を終える（終了点）</translation>
        </message>
        <message>
            <source>Scroll back one screen</source>
            <translation>1 画面前へスクロール</translation>
        </message>
        <message>
            <source>Scroll forward one screen</source>
            <translation>1 画面後ろへスクロール</translation>
        </message>
        <message>
            <source>Duplicate the selection</source>
            <translation>選択範囲を複製</translation>
        </message>
        <message>
            <source>Bypass all effects (compare)</source>
            <translation>エフェクトをすべて外して聞く（聞き比べ）</translation>
        </message>
        <message>
            <source>Switch 1CH / 2CH</source>
            <translation>1CH／2CH を切り替え</translation>
        </message>
        <message>
            <source>Reset the peak values and loudness</source>
            <translation>ピーク値とラウドネスをリセット</translation>
        </message>
        <message>
            <source>Extend the selection</source>
            <translation>選択範囲を広げる</translation>
        </message>
        <message>
            <source>Move</source>
            <translation>移動</translation>
        </message>
        <message>
            <source>How to use</source>
            <translation>使い方</translation>
        </message>
        <message>
            <source>EFFECTS BYPASSED</source>
            <translation>エフェクトなし</translation>
        </message>
        <message>
            <source>Playback without the effects, to compare (Ctrl+B). Export always uses the effects.</source>
            <translation>エフェクトを外して再生しています（Ctrl+B で戻す）。書き出しには必ずエフェクトがかかります。</translation>
        </message>
        <message>
            <source>Moving</source>
            <translation>移動</translation>
        </message>
        <message>
            <source>Selecting</source>
            <translation>選択</translation>
        </message>
        <message>
            <source>Editing</source>
            <translation>編集</translation>
        </message>
        <message>
            <source>View and meters</source>
            <translation>表示とメーター</translation>
        </message>
        <message>
            <source>Channels and effects</source>
            <translation>チャンネルとエフェクト</translation>
        </message>
        <message>
            <source>Files</source>
            <translation>ファイル</translation>
        </message>
        <message>
            <source>Knobs: drag up or down (Shift: fine), wheel, or arrow keys; double-click returns to the default; right-click to type a value.</source>
            <translation>つまみ：上下にドラッグ（Shift で細かく）、ホイール、矢印キーで回します。ダブルクリックで初期値、右クリックで数値を入力。</translation>
        </message>
        <message>
            <source>Close</source>
            <translation>閉じる</translation>
        </message>
        <message>
            <source>Effects bypassed: you hear the sound without them. Ctrl+B again to hear them.</source>
            <translation>エフェクトを外して再生しています。Ctrl+B でもう一度かけます。</translation>
        </message>
        <message>
            <source>Effects on.</source>
            <translation>エフェクトをかけて再生しています。</translation>
        </message>
        <message>
            <source>In point %1</source>
            <translation>開始点 %1</translation>
        </message>
        <message>
            <source>Out point %1</source>
            <translation>終了点 %1</translation>
        </message>
        <message>
            <source>Duplicate</source>
            <translation>複製</translation>
        </message>
        <message>
            <source>Zoom in vertically</source>
            <translation>縦に拡大</translation>
        </message>
        <message>
            <source>Zoom out vertically</source>
            <translation>縦に縮小</translation>
        </message>
        <message>
            <source>Fit vertically to the loudest part on screen</source>
            <translation>縦を画面内のいちばん大きい音に合わせる</translation>
        </message>
        <message>
            <source>Vertical zoom back to full scale</source>
            <translation>縦の拡大を元に戻す（×1）</translation>
        </message>
        <message>
            <source>Vertical zoom. Click to go back to full scale (Ctrl+7).</source>
            <translation>縦の拡大率。クリックで元に戻します（Ctrl+7）。</translation>
        </message>
        <message>
            <source>Height ×1</source>
            <translation>高さ ×1</translation>
        </message>
        <message>
            <source>Height ×%1  +%2 dB</source>
            <translation>高さ ×%1  +%2 dB</translation>
        </message>
        <message>
            <source>Mouse: drag to select (it snaps to clip edges; hold Alt to stop that), Shift+click to extend, double-click a clip to select it, click the time ruler to move the playhead. Wheel: scroll; Ctrl+wheel: zoom; Shift+wheel or Alt+wheel: vertical zoom. Drag the small squares at the top corners of a clip to make its fades.</source>
            <translation>マウス：ドラッグで範囲を選択（クリップの端に吸い付きます。Alt を押すと吸い付きません）、Shift＋クリックで範囲を広げる、クリップをダブルクリックでそのクリップを選択、時間の目盛りをクリックで再生位置を移動。ホイール：スクロール、Ctrl＋ホイール：横の拡大・縮小、Shift＋ホイール（または Alt＋ホイール）：縦の拡大・縮小。クリップ上端の角にある小さな四角をドラッグするとフェードを付けられます。</translation>
        </message>
        <message>
            <source>Add a marker</source>
            <translation>マーカーを追加</translation>
        </message>
        <message>
            <source>Previous marker</source>
            <translation>前のマーカー</translation>
        </message>
        <message>
            <source>Next marker</source>
            <translation>次のマーカー</translation>
        </message>
        <message>
            <source>Show markers and media</source>
            <translation>マーカーとメディアを表示</translation>
        </message>
        <message>
            <source>Marker list</source>
            <translation>マーカー一覧</translation>
        </message>
        <message>
            <source>Media explorer</source>
            <translation>メディアエクスプローラー</translation>
        </message>
        <message>
            <source>Use a preset</source>
            <translation>プリセットを使う</translation>
        </message>
        <message>
            <source>(no presets yet)</source>
            <translation>（プリセットはまだありません）</translation>
        </message>
        <message>
            <source>Save the effect settings as a preset…</source>
            <translation>エフェクトの設定をプリセットとして保存…</translation>
        </message>
        <message>
            <source>Time</source>
            <translation>時間</translation>
        </message>
        <message>
            <source>Level</source>
            <translation>音量</translation>
        </message>
        <message>
            <source>Markers</source>
            <translation>マーカー</translation>
        </message>
        <message>
            <source>Add a marker here</source>
            <translation>ここにマーカーを追加</translation>
        </message>
        <message>
            <source>Rename marker “%1”…</source>
            <translation>マーカー「%1」の名前を変更…</translation>
        </message>
        <message>
            <source>Delete marker “%1”</source>
            <translation>マーカー「%1」を削除</translation>
        </message>
        <message>
            <source>Delete marker</source>
            <translation>マーカーの削除</translation>
        </message>
        <message>
            <source>Marker %1</source>
            <translation>マーカー %1</translation>
        </message>
        <message>
            <source>Add marker</source>
            <translation>マーカーの追加</translation>
        </message>
        <message>
            <source>Added %1 at %2. Double-click its flag or the name in the list to rename it.</source>
            <translation>%2 に「%1」を追加しました。旗か一覧の名前をダブルクリックすると名前を変えられます。</translation>
        </message>
        <message>
            <source>No marker after this point</source>
            <translation>ここより後ろにマーカーはありません</translation>
        </message>
        <message>
            <source>No marker before this point</source>
            <translation>ここより前にマーカーはありません</translation>
        </message>
        <message>
            <source>User manual (PDF)</source>
            <translation>ユーザーマニュアル（PDF）</translation>
        </message>
        <message>
            <source>Normalize (peak) to −1 dBFS</source>
            <translation>ノーマライズ（ピーク）−1 dBFS</translation>
        </message>
        <message>
            <source>Normalize (average)…</source>
            <translation>ノーマライズ（平均）…</translation>
        </message>
        <message>
            <source>De-esser</source>
            <translation>ディエッサー</translation>
        </message>
        <message>
            <source>Cancel</source>
            <translation>キャンセル</translation>
        </message>
        <message>
            <source>Measuring the level…</source>
            <translation>音量を測っています…</translation>
        </message>
        <message>
            <source>The range is too short or too quiet to measure.</source>
            <translation>範囲が短すぎるか小さすぎて、測れません。</translation>
        </message>
        <message>
            <source>Normalize (average)</source>
            <translation>ノーマライズ（平均）</translation>
        </message>
        <message>
            <source>Limiter on/off</source>
            <translation>リミッターのオン／オフ</translation>
        </message>
        <message>
            <source>Normalized: %1%2 dB (the average is now %3 %4, before the effects)</source>
            <translation>ノーマライズしました：%1%2 dB（平均がエフェクト前で %3 %4 になりました）</translation>
        </message>
        <message>
            <source>Measuring the DC offset…</source>
            <translation>DC オフセットを測っています…</translation>
        </message>
        <message>
            <source>Export L and R as two mono files…</source>
            <translation>L と R を別々のモノラルファイルに書き出す…</translation>
        </message>
        <message>
            <source>Bring back the original waveform</source>
            <translation>元の波形に戻す</translation>
        </message>
        <message>
            <source>The original waveform is back in this range.</source>
            <translation>この範囲を元の波形に戻しました。</translation>
        </message>
        <message>
            <source>P&amp;rocessing</source>
            <translation>プロセッシング(&amp;R)</translation>
        </message>
        <message>
            <source>Processing</source>
            <translation>プロセッシング</translation>
        </message>
        <message>
            <source>Momentary peak reduction…</source>
            <translation>瞬間的ピークリダクション…</translation>
        </message>
        <message>
            <source>Bring back the original waveform (undo peak reduction and DC removal)</source>
            <translation>元の波形に戻す（ピークリダクション・DC 除去の取り消し）</translation>
        </message>
        <message>
            <source>Remove DC offset</source>
            <translation>DC オフセットを除去</translation>
        </message>
        <message>
            <source>Opened %1. An audio file has changed since, so its waveform repairs were left out.</source>
            <translation>%1 を開きました。音声ファイルが前と変わっているため、その波形の修正（ピークリダクション・DC 除去）は外しました。</translation>
        </message>
        <message>
            <source>The DC offset has been removed already.</source>
            <translation>DC オフセットは、すでに取り除いてあります。</translation>
        </message>
        <message>
            <source>There is no DC offset: nothing was changed.</source>
            <translation>DC オフセットはありません。何も変えていません。</translation>
        </message>
        <message>
            <source>DC offset removed (L %1 · R %2). The audio file itself is not changed.</source>
            <translation>DC オフセットを取り除きました（L %1 ・ R %2）。元の音声ファイルは変わりません。</translation>
        </message>
        <message>
            <source>Looking for momentary peaks…</source>
            <translation>瞬間的なピークを探しています…</translation>
        </message>
        <message>
            <source>Momentary peak reduction</source>
            <translation>瞬間的ピークリダクション</translation>
        </message>
        <message>
            <source>Momentary peaks reduced: %1. The audio file itself is not changed.</source>
            <translation>瞬間的なピークを %1 か所で抑えました。元の音声ファイルは変わりません。</translation>
        </message>
        <message>
            <source>No momentary peaks were found.</source>
            <translation>瞬間的なピークは見つかりませんでした。</translation>
        </message>
        <message>
            <source>There is no reduced peak in this range. To bring back a DC offset, clear the selection first.</source>
            <translation>この範囲に、ピークを抑えた場所はありません。DC オフセットの除去を取り消すには、先に選択を解除してください。</translation>
        </message>
    </context>
    <context>
        <name>tc::MarkerPanel</name>
        <message>
            <source>Add</source>
            <translation>追加</translation>
        </message>
        <message>
            <source>Add a marker at the cursor or the position heard (K)</source>
            <translation>カーソルの位置（再生中は聞こえている位置）にマーカーを追加（K）</translation>
        </message>
        <message>
            <source>Rename</source>
            <translation>名前の変更</translation>
        </message>
        <message>
            <source>Change the name of the marker (F2, or double-click the name)</source>
            <translation>マーカーの名前を変える（F2、または名前をダブルクリック）</translation>
        </message>
        <message>
            <source>Delete</source>
            <translation>削除</translation>
        </message>
        <message>
            <source>Delete the chosen markers (Delete)</source>
            <translation>選んだマーカーを削除（Delete）</translation>
        </message>
        <message>
            <source>Find a marker by name</source>
            <translation>名前でマーカーを探す</translation>
        </message>
        <message>
            <source>Time</source>
            <translation>時間</translation>
        </message>
        <message>
            <source>Name</source>
            <translation>名前</translation>
        </message>
        <message>
            <source>Click a marker to go there. Double-click the name to change it; double-click the time to play from there.</source>
            <translation>クリックでその位置へ移ります。名前をダブルクリックで名前の変更、時刻をダブルクリックでそこから再生します。</translation>
        </message>
        <message>
            <source>Rename marker</source>
            <translation>マーカーの名前の変更</translation>
        </message>
        <message>
            <source>No markers yet. Press K (or Add) while playing or at the cursor.</source>
            <translation>マーカーはまだありません。再生中またはカーソルの位置で K（または「追加」）を押します。</translation>
        </message>
        <message>
            <source>Delete marker</source>
            <translation>マーカーの削除</translation>
        </message>
        <message>
            <source>Delete markers</source>
            <translation>マーカーの削除</translation>
        </message>
        <message>
            <source>Go here</source>
            <translation>ここへ移動</translation>
        </message>
        <message>
            <source>Play from here</source>
            <translation>ここから再生</translation>
        </message>
        <message>
            <source>Select up to the next marker</source>
            <translation>次のマーカーまで選択</translation>
        </message>
        <message>
            <source>Add a marker here (K)</source>
            <translation>マーカーを追加（K）</translation>
        </message>
        <message>
            <source>Delete all markers…</source>
            <translation>マーカーをすべて削除…</translation>
        </message>
        <message>
            <source>Markers</source>
            <translation>マーカー</translation>
        </message>
        <message>
            <source>Delete all markers</source>
            <translation>マーカーをすべて削除</translation>
        </message>
        <message>
            <source>Markers: %1</source>
            <translation>マーカー：%1 個</translation>
        </message>
        <message>
            <source>Delete all markers (%1)?</source>
            <translation>マーカーをすべて（%1 個）削除しますか？</translation>
        </message>
    </context>
    <context>
        <name>tc::MediaPanel</name>
        <message>
            <source>Up one folder (Backspace)</source>
            <translation>ひとつ上のフォルダー（Backspace）</translation>
        </message>
        <message>
            <source>Choose a folder…</source>
            <translation>フォルダーを選ぶ…</translation>
        </message>
        <message>
            <source>Read the folder again</source>
            <translation>フォルダーを読み直す</translation>
        </message>
        <message>
            <source>Folder shown. Type a path and press Enter to go there.</source>
            <translation>表示しているフォルダー。パスを入力して Enter で移ります。</translation>
        </message>
        <message>
            <source>Find by file name</source>
            <translation>ファイル名で探す</translation>
        </message>
        <message>
            <source>Name</source>
            <translation>名前</translation>
        </message>
        <message>
            <source>Length</source>
            <translation>長さ</translation>
        </message>
        <message>
            <source>Format</source>
            <translation>形式</translation>
        </message>
        <message>
            <source>Double-click a file to import it, or drag it onto the waveform. Space listens to it. Files used in this project are shown in bold.</source>
            <translation>ダブルクリックか、波形へのドラッグで取り込みます。Space で試聴します。太字はこのプロジェクトで使っているファイルです。</translation>
        </message>
        <message>
            <source>Listen to the chosen file (Space in the list)</source>
            <translation>選んだファイルを試聴（一覧で Space）</translation>
        </message>
        <message>
            <source>Choose a file to listen to it</source>
            <translation>ファイルを選ぶと試聴できます</translation>
        </message>
        <message>
            <source>Import the chosen files</source>
            <translation>選んだファイルを取り込む</translation>
        </message>
        <message>
            <source>Choose a folder</source>
            <translation>フォルダーを選ぶ</translation>
        </message>
        <message>
            <source>Cannot read</source>
            <translation>読めません</translation>
        </message>
        <message>
            <source>Open</source>
            <translation>開く</translation>
        </message>
        <message>
            <source>Listen</source>
            <translation>試聴</translation>
        </message>
        <message>
            <source>Import</source>
            <translation>取り込み</translation>
        </message>
        <message>
            <source>Show in Explorer</source>
            <translation>エクスプローラーで表示</translation>
        </message>
        <message>
            <source>Rename…</source>
            <translation>名前の変更…</translation>
        </message>
        <message>
            <source>Move to the Recycle Bin…</source>
            <translation>ごみ箱へ移動…</translation>
        </message>
        <message>
            <source>This file is used in the project.</source>
            <translation>このファイルはプロジェクトで使っています。</translation>
        </message>
        <message>
            <source>Rename</source>
            <translation>名前の変更</translation>
        </message>
        <message>
            <source>New name:</source>
            <translation>新しい名前：</translation>
        </message>
        <message>
            <source>This name cannot be used, or a file with this name is already there.</source>
            <translation>この名前は使えないか、同じ名前のファイルがもうあります。</translation>
        </message>
        <message>
            <source>The name could not be changed.</source>
            <translation>名前を変えられませんでした。</translation>
        </message>
        <message>
            <source>Move to the Recycle Bin</source>
            <translation>ごみ箱へ移動</translation>
        </message>
        <message>
            <source>Move the folder “%1” and everything in it to the Recycle Bin?</source>
            <translation>フォルダー「%1」を中身ごとごみ箱へ移しますか？</translation>
        </message>
        <message>
            <source>Move “%1” to the Recycle Bin?</source>
            <translation>「%1」をごみ箱へ移しますか？</translation>
        </message>
        <message>
            <source>“%1” could not be moved to the Recycle Bin.</source>
            <translation>「%1」をごみ箱へ移せませんでした。</translation>
        </message>
        <message>
            <source>New folder…</source>
            <translation>新しいフォルダー…</translation>
        </message>
        <message>
            <source>New folder</source>
            <translation>新しいフォルダー</translation>
        </message>
        <message>
            <source>Name:</source>
            <translation>名前：</translation>
        </message>
        <message>
            <source>The folder could not be made.</source>
            <translation>フォルダーを作れませんでした。</translation>
        </message>
        <message>
            <source>Open the folder in Explorer</source>
            <translation>フォルダーをエクスプローラーで開く</translation>
        </message>
        <message>
            <source>Reading %1…</source>
            <translation>%1 を読み込み中…</translation>
        </message>
        <message>
            <source>Cannot read: %1</source>
            <translation>読めません：%1</translation>
        </message>
    </context>
    <context>
        <name>tc::MeterPanel</name>
        <message>
            <source>Phase %1</source>
            <translation>位相 %1</translation>
        </message>
        <message>
            <source>Momentary</source>
            <translation>Momentary</translation>
        </message>
        <message>
            <source>Short-term</source>
            <translation>Short-term</translation>
        </message>
        <message>
            <source>Integrated</source>
            <translation>Integrated</translation>
        </message>
        <message>
            <source>Sample peak in dBFS. Click the numbers or the OVER lamps to reset them.</source>
            <translation>サンプルピーク（dBFS）。数字か OVER をクリックするとリセットします。</translation>
        </message>
        <message>
            <source>Goniometer (L/R scope) and phase correlation: +1 is mono, 0 is wide stereo, below 0 is out of phase.</source>
            <translation>ゴニオメーター（左右の関係）と位相相関：+1 はモノラル、0 は広いステレオ、マイナスは左右が逆相。</translation>
        </message>
        <message>
            <source>Loudness (ITU-R BS.1770). Click to measure the integrated value again.</source>
            <translation>ラウドネス（ITU-R BS.1770）。クリックで Integrated を測り直します。</translation>
        </message>
        <message>
            <source>0 VU = %1 dBFS</source>
            <translation>0 VU = %1 dBFS</translation>
        </message>
        <message>
            <source>The digital level that reads 0 VU (−18 dBFS is the usual choice; −20 for film, −14 for loud music)</source>
            <translation>0 VU にあたるデジタルの値（ふつうは −18 dBFS、映画は −20、大きめの音楽は −14）</translation>
        </message>
    </context>
    <context>
        <name>tc::Mp3Reader</name>
        <message>
            <source>This MP3 file cannot be read.</source>
            <translation>この MP3 ファイルは読めません。</translation>
        </message>
    </context>
    <context>
        <name>tc::Mp3Writer</name>
        <message>
            <source>MP3 files are written at 44.1 kHz or 48 kHz.</source>
            <translation>MP3 は 44.1 kHz か 48 kHz で書き出します。</translation>
        </message>
        <message>
            <source>The MP3 encoder could not be started.</source>
            <translation>MP3 エンコーダーを開始できませんでした。</translation>
        </message>
        <message>
            <source>The MP3 encoder does not accept these settings.</source>
            <translation>MP3 エンコーダーがこの設定を受け付けません。</translation>
        </message>
        <message>
            <source>MP3 encoding failed (%1).</source>
            <translation>MP3 のエンコードに失敗しました（%1）。</translation>
        </message>
    </context>
    <context>
        <name>tc::NewProjectDialog</name>
        <message>
            <source>New project</source>
            <translation>新しいプロジェクト</translation>
        </message>
        <message>
            <source>Check the format of the project</source>
            <translation>プロジェクトの形式を確認してください</translation>
        </message>
        <message>
            <source>Sample rate</source>
            <translation>サンプリング周波数</translation>
        </message>
        <message>
            <source>Bit depth (for export)</source>
            <translation>ビット数（書き出し用）</translation>
        </message>
        <message>
            <source>Channels</source>
            <translation>チャンネル</translation>
        </message>
        <message>
            <source>2CH (stereo)</source>
            <translation>2CH（ステレオ）</translation>
        </message>
        <message>
            <source>1CH (mono)</source>
            <translation>1CH（モノラル）</translation>
        </message>
        <message>
            <source>Editing is done in 32-bit float. The bit depth is what files are exported with (it can be changed when exporting). The sample rate cannot be changed later; files with another rate are converted when imported.</source>
            <translation>編集は 32 ビット浮動小数で行います。ビット数は書き出すファイルの形式です（書き出すときにも変えられます）。サンプリング周波数はあとから変えられません。違う周波数のファイルは取り込むときに変換します。</translation>
        </message>
        <message>
            <source>Create</source>
            <translation>作成</translation>
        </message>
    </context>
    <context>
        <name>tc::NormalizeDialog</name>
        <message>
            <source>Normalize to an average level</source>
            <translation>平均の音量にノーマライズ</translation>
        </message>
        <message>
            <source>Now (before the effects): loudness %1 LUFS · RMS %2 dBFS · peak %3 dBFS</source>
            <translation>いま（エフェクト前）：ラウドネス %1 LUFS・RMS %2 dBFS・ピーク %3 dBFS</translation>
        </message>
        <message>
            <source>Loudness (LUFS, how loud it sounds)</source>
            <translation>ラウドネス（LUFS、耳で聞いた大きさ）</translation>
        </message>
        <message>
            <source>RMS (the average of the waveform)</source>
            <translation>RMS（波形の平均）</translation>
        </message>
        <message>
            <source>Measure by</source>
            <translation>測り方</translation>
        </message>
        <message>
            <source>Target</source>
            <translation>目標</translation>
        </message>
        <message>
            <source>Common:</source>
            <translation>よく使う値：</translation>
        </message>
        <message>
            <source>Broadcast −24 (Japan)</source>
            <translation>放送 −24（日本）</translation>
        </message>
        <message>
            <source>Broadcast −23 (EBU)</source>
            <translation>放送 −23（EBU）</translation>
        </message>
        <message>
            <source>Podcast −16</source>
            <translation>ポッドキャスト −16</translation>
        </message>
        <message>
            <source>Streaming −14</source>
            <translation>配信 −14</translation>
        </message>
        <message>
            <source>Turn on the limiter so the peaks stay under the ceiling</source>
            <translation>リミッターをオンにして、ピークを上限の下に収める</translation>
        </message>
        <message>
            <source>Normalize</source>
            <translation>ノーマライズ</translation>
        </message>
        <message>
            <source>This range is too short or too quiet to measure.</source>
            <translation>この範囲は短すぎるか小さすぎて、測れません。</translation>
        </message>
        <message>
            <source>Change: %1 dB · the peak becomes %2 dBFS</source>
            <translation>変化：%1 dB・ピークは %2 dBFS になります</translation>
        </message>
        <message>
            <source>Above the limiter's ceiling (%1 dBFS): the limiter will hold the peaks.</source>
            <translation>リミッターの上限（%1 dBFS）を超えますが、リミッターがピークを抑えます。</translation>
        </message>
        <message>
            <source>The peaks go above %1 dBFS. Without the limiter they may clip.</source>
            <translation>ピークが %1 dBFS を超えます。リミッターがないと音が割れることがあります。</translation>
        </message>
    </context>
    <context>
        <name>tc::PcmReader</name>
        <message>
            <source>The file cannot be opened: %1</source>
            <translation>ファイルを開けません：%1</translation>
        </message>
        <message>
            <source>The file is empty or too short.</source>
            <translation>ファイルが空か、短すぎます。</translation>
        </message>
        <message>
            <source>This is not a WAV file.</source>
            <translation>WAV ファイルではありません。</translation>
        </message>
        <message>
            <source>The WAV file has no format chunk before its data.</source>
            <translation>この WAV ファイルには、データの前に形式の情報がありません。</translation>
        </message>
        <message>
            <source>%1-bit WAV files are not supported.</source>
            <translation>%1 ビットの WAV ファイルには対応していません。</translation>
        </message>
        <message>
            <source>This WAV file is compressed (format %1). Only PCM and float WAV files can be read.</source>
            <translation>この WAV ファイルは圧縮されています（形式 %1）。読めるのは PCM と浮動小数の WAV だけです。</translation>
        </message>
        <message>
            <source>The WAV file has an invalid format.</source>
            <translation>WAV ファイルの形式が正しくありません。</translation>
        </message>
        <message>
            <source>The WAV file has an unusual block layout and cannot be read.</source>
            <translation>この WAV ファイルはデータの並びが特殊なため読めません。</translation>
        </message>
        <message>
            <source>The WAV file has no audio data.</source>
            <translation>WAV ファイルに音声データがありません。</translation>
        </message>
        <message>
            <source>This is not an AIFF file.</source>
            <translation>AIFF ファイルではありません。</translation>
        </message>
        <message>
            <source>The AIFF file has no audio data.</source>
            <translation>AIFF ファイルに音声データがありません。</translation>
        </message>
        <message>
            <source>%1-bit AIFF files are not supported.</source>
            <translation>%1 ビットの AIFF ファイルには対応していません。</translation>
        </message>
        <message>
            <source>This AIFF-C file is compressed (%1) and cannot be read.</source>
            <translation>この AIFF-C ファイルは圧縮されている（%1）ため読めません。</translation>
        </message>
        <message>
            <source>The AIFF file has an invalid format.</source>
            <translation>AIFF ファイルの形式が正しくありません。</translation>
        </message>
    </context>
    <context>
        <name>tc::Player</name>
        <message>
            <source>Windows audio is not available (%1).</source>
            <translation>Windows の音声機能を使えません（%1）。</translation>
        </message>
        <message>
            <source>No audio output device was found.</source>
            <translation>音声の出力先が見つかりません。</translation>
        </message>
        <message>
            <source>The audio device cannot be used (%1).</source>
            <translation>オーディオデバイスを使えません（%1）。</translation>
        </message>
        <message>
            <source>The audio device does not accept the format (%1).</source>
            <translation>オーディオデバイスがこの形式を受け付けません（%1）。</translation>
        </message>
        <message>
            <source>The audio device cannot be used.</source>
            <translation>オーディオデバイスを使えません。</translation>
        </message>
        <message>
            <source>Playback could not start (%1).</source>
            <translation>再生を始められませんでした（%1）。</translation>
        </message>
        <message>
            <source>The audio device stopped working (%1).</source>
            <translation>オーディオデバイスが止まりました（%1）。</translation>
        </message>
    </context>
    <context>
        <name>tc::Project</name>
        <message>
            <source>The project cannot be saved: %1</source>
            <translation>プロジェクトを保存できません：%1</translation>
        </message>
        <message>
            <source>The project cannot be opened: %1</source>
            <translation>プロジェクトを開けません：%1</translation>
        </message>
        <message>
            <source>This is not a Tapecut project file.</source>
            <translation>Tapecut のプロジェクトファイルではありません。</translation>
        </message>
        <message>
            <source>This project was saved by a newer version of Tapecut.</source>
            <translation>このプロジェクトは新しいバージョンの Tapecut で保存されています。</translation>
        </message>
        <message>
            <source>The project has an unsupported sample rate.</source>
            <translation>プロジェクトのサンプリング周波数に対応していません。</translation>
        </message>
    </context>
    <context>
        <name>tc::SettingsDialog</name>
        <message>
            <source>Settings</source>
            <translation>設定</translation>
        </message>
        <message>
            <source>Display</source>
            <translation>表示</translation>
        </message>
        <message>
            <source>Same as Windows</source>
            <translation>Windows に合わせる</translation>
        </message>
        <message>
            <source>Dark</source>
            <translation>ダーク</translation>
        </message>
        <message>
            <source>Light</source>
            <translation>ライト</translation>
        </message>
        <message>
            <source>Scroll with the playhead</source>
            <translation>再生位置に合わせてスクロール</translation>
        </message>
        <message>
            <source>Language</source>
            <translation>言語</translation>
        </message>
        <message>
            <source>Look</source>
            <translation>表示の色</translation>
        </message>
        <message>
            <source>Playback</source>
            <translation>再生</translation>
        </message>
        <message>
            <source>Windows default</source>
            <translation>Windows の既定</translation>
        </message>
        <message>
            <source>Output device</source>
            <translation>出力先</translation>
        </message>
        <message>
            <source>Editing</source>
            <translation>編集</translation>
        </message>
        <message>
            <source>Nothing (hard cut)</source>
            <translation>なにもしない（そのままつなぐ）</translation>
        </message>
        <message>
            <source>Crossfade</source>
            <translation>クロスフェード</translation>
        </message>
        <message>
            <source>Fade out / fade in</source>
            <translation>フェードアウト／フェードイン</translation>
        </message>
        <message>
            <source>Show the import check also when the format is the same</source>
            <translation>形式が同じときも取り込みの確認を出す</translation>
        </message>
        <message>
            <source>At a cut</source>
            <translation>つなぎ目</translation>
        </message>
        <message>
            <source>Length at a cut</source>
            <translation>つなぎ目の長さ</translation>
        </message>
        <message>
            <source>Fade curve</source>
            <translation>フェードのカーブ</translation>
        </message>
        <message>
            <source>Crossfade curve</source>
            <translation>クロスフェードのカーブ</translation>
        </message>
        <message>
            <source>Export and cache</source>
            <translation>書き出しと作業用ファイル</translation>
        </message>
        <message>
            <source>All (%1)</source>
            <translation>すべて（%1）</translation>
        </message>
        <message>
            <source>Export threads</source>
            <translation>書き出しのスレッド数</translation>
        </message>
        <message>
            <source>Clear</source>
            <translation>消去</translation>
        </message>
        <message>
            <source>Decoded audio</source>
            <translation>展開した音声</translation>
        </message>
        <message>
            <source>%1 MB in %2</source>
            <translation>%1 MB（%2）</translation>
        </message>
        <message>
            <source>OK</source>
            <translation>OK</translation>
        </message>
    </context>
    <context>
        <name>tc::SidePanel</name>
        <message>
            <source>Markers</source>
            <translation>マーカー</translation>
        </message>
        <message>
            <source>Media</source>
            <translation>メディア</translation>
        </message>
    </context>
    <context>
        <name>tc::Source</name>
        <message>
            <source>The cache file cannot be opened: %1</source>
            <translation>作業用ファイルを開けません：%1</translation>
        </message>
        <message>
            <source>The cache file is incomplete.</source>
            <translation>作業用ファイルが不完全です。</translation>
        </message>
        <message>
            <source>The cache file cannot be mapped: %1</source>
            <translation>作業用ファイルを読み込めません：%1</translation>
        </message>
    </context>
    <context>
        <name>tc::WaveformView</name>
        <message>
            <source>Missing file</source>
            <translation>ファイルがありません</translation>
        </message>
        <message>
            <source>Silence</source>
            <translation>無音</translation>
        </message>
        <message>
            <source>Drop WAV, AIFF or MP3 files here, or use File &gt; Import (Ctrl+I).</source>
            <translation>WAV・AIFF・MP3 ファイルをここにドロップするか、「ファイル」&gt;「音声を取り込む」（Ctrl+I）を使ってください。</translation>
        </message>
        <message>
            <source>Drag to change the fade-in</source>
            <translation>ドラッグでフェードインを変更</translation>
        </message>
        <message>
            <source>Drag to change the fade-out</source>
            <translation>ドラッグでフェードアウトを変更</translation>
        </message>
        <message>
            <source>Fade-in %1</source>
            <translation>フェードイン %1</translation>
        </message>
        <message>
            <source>Fade-out %1</source>
            <translation>フェードアウト %1</translation>
        </message>
        <message>
            <source>Fade-in</source>
            <translation>フェードイン</translation>
        </message>
        <message>
            <source>Fade-out</source>
            <translation>フェードアウト</translation>
        </message>
        <message>
            <source>Vertical zoom fitted to the loudest part on screen (%1 dBFS).</source>
            <translation>縦の拡大を、画面内のいちばん大きい音（%1 dBFS）に合わせました。</translation>
        </message>
        <message>
            <source>Marker “%1”: drag to move it, double-click to rename it</source>
            <translation>マーカー「%1」：ドラッグで移動、ダブルクリックで名前の変更</translation>
        </message>
        <message>
            <source>Move marker</source>
            <translation>マーカーの移動</translation>
        </message>
    </context>
</TS>