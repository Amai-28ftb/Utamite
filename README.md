## 概要
歌声合成ソフトのプロジェクトファイル(PF)を読み込んで、ピッチカーブと歌詞つきのピアノロールとして表示する調声晒し用スクリプトです。
読み方は「歌 見て」です。

詳しい使い方については [Notion](https://bitl.to/6D62) の [Utamite Wiki](https://bitl.to/6D63) をご覧ください。

[UtaViewer](https://github.com/ryder-flyder/utaviewer)(ryderflyder 氏、MIT License)を元に、AviUtl2 向けに機能を足したり減らしたりしています。


対応形式は以下の通りです。
- Synthesizer V：.svp
- VOCALOID：.vsqx / .vsq / .vpr / .vprx
- CeVIO：.ccs
- VoiSona：.tssln
- UTAU：.ust
- OpenUtau：.ustx
- MIDI：.mid
- MusicXML：.musicxml / .xml / .mxl
- NEUTRINO：score.xml / プロジェクトフォルダを zip にしたもの


## 配布先について
- [Github](https://github.com/Amai-28ftb/Utamite)：ここです。配布物(zip)は [Releases](https://github.com/Amai-28ftb/Utamite/releases) に置いています。


## 注意事項
- AI にコーディングを手伝って貰っています。使用前にご了承ください。
- コードとコメントの記述・整理に Claude Code を利用しています。
- プロジェクトファイルの解析と描画は .mod2 で行っています。そのため、.obj2 と .anm2 単体では動作しません。
- PSDToolKit連携(非公式) は [PSDToolKit](https://github.com/oov/aviutl2_psdtoolkit2) の内部の仕組みを使っているため、[PSDToolKit](https://github.com/oov/aviutl2_psdtoolkit2) の更新で動かなくなることがあります。
- 音声は再生しません。音声ファイルは Aviutl2 のレイヤーに置いてください。
- 現在はβ版ですので、バグや不具合が多いと思いますがご了承ください。

## 使用方法
- [Releases](https://github.com/Amai-28ftb/Utamite/releases) から zip をダウンロードして、解凍してください。
- 解凍したフォルダの中の `Script` フォルダにある `@Utamite.obj2`・`@Utamite.anm2`・`Utamite.mod2` の3つを、`C:\ProgramData\aviutl2\Script` か、その中に作ったフォルダに置いてください。その際、全て同じフォルダに置いてください。
- `License` フォルダにはライセンス文が入っています。動作には不要ですが、Script を配布する時は一緒に同梱してください。`package.txt` は説明書です。
- カスタムオブジェクトの「Utamite」を置いて、PF(Project File) を選んでください。PF は保存し直すと自動で読み直します。
- 配色や動きを変更したい場合は アニメーション効果を Utamite のオブジェクトに付けてください。テーマ設定が付けられていない場合は自動で PF の種類に合わせた配色になります。
- 「歌詞表示(テキスト)」の歌詞は以下の様に書きます。
  - 行の頭に `01:23 歌詞` の様に時間と半角か全角のスペースを書くと、その時間で切り替わります(`[01:23.45]` の形も使えます)。
  - 表示タイミングを「中間点の位置」にすると、最初の中間点で1行目、以降は中間点ごとに次の行へ切り替わります。空行をまとめて書くと、何も表示しない区間を作れます。
  - `|漢字<かんじ>` 若しくは `｜漢字《かんじ》` でルビを振ることができます。

## 内容物
### @Utamite.obj2
- Utamite：PF を読み込み、ノート・ピッチカーブ・歌詞をピアノロールで表示します。
- 歌詞表示(テキスト)：入力欄かテキストファイルの歌詞を、行ごとに切り替えて表示します。
### @Utamite.anm2
- テーマ設定(VOCALOID 4風)：配色を VOCALOID 4 風にします。設定後、任意の色を変更可能です。
- テーマ設定(VOCALOID 6風)：配色を VOCALOID 6 風にします。同上。
- テーマ設定(Synthesizer V風)：配色を Synthesizer V 風にします。同上。
- テーマ設定(CeVIO AI風)：配色を CeVIO AI 風にします。同上。
- テーマ設定(VoiSona風)：配色を VoiSona 風にします。同上。
- テーマ設定(OpenUtau風)：配色を OpenUtau 風にします。同上。
- テーマ設定(UTAU風)：配色を UTAU 風にします。同上。ノートも UTAU 風(下側の線とエンベロープの枠)で描き、.ust のエンベロープを読み込むこともできます。
- 歌詞アニメーション：ノートの歌詞が、歌い始めに飛び上がり、歌っている間はふよふよ浮かび、歌い終わりに戻ります。軌道のトラックバーで動きの形を決められます([AUL Receptor](https://github.com/Amai-28ftb/AUL-Receptor)と同じ形式)。
- PSDToolKit連携(非公式)：歌っている歌詞の母音を [PSDToolKit](https://github.com/oov/aviutl2_psdtoolkit2) に送り、「口パク 開閉のみ」「口パク あいうえお」でキャラクターの口を動かします。 [PSDToolKit](https://github.com/oov/aviutl2_psdtoolkit2) は別途導入してください。
- グロー：ノート・ピッチ線・歌詞・パーティクル・再生バー・再生箇所を光らせます。
### Utamite.mod2
- .obj2 と .anm2 から渡された情報を処理して返します。`@Utamite.obj2` と `@Utamite.anm2` はこれがないと動作しません。


## 元にしたツールについて
[UtaViewer](https://github.com/ryder-flyder/utaviewer) からの変更箇所は以下の通りです。
- AviUtl2 + Plugin / Script で代替可能無ため、書き出し、音声の再生と波形表示、背景画像、立ち絵は入れていません。
- カラオケ風の歌詞の枠は入れていません。代わりに「歌詞表示(テキスト)」があります。
- テーマは選択式ではなく、テーマ設定(〜風) のアニメーション効果で配色を変えます。
- Synthesizer V と VOCALOID は、エディタに表示されるピッチの多くを歌声エンジンが作っていて、PF には保存されていません。「エンジンのピッチを推定で補う(SV/VOCALOID)」が ON の時は、ノートのつなぎ目・しゃくり・ビブラートを推定して描画します。エディタの表示とは完全には一致しませんのでご了承ください。


## 規約的な何か
### Script を利用した動画について(AviUtl2 で使う方向け)
- Script を使って動画を作る分には、ライセンスの表記やスクリプト作者への連絡は必要ありません。 していただいても構いませんが、任意です。
- Script使用した動画の親登録は任意です。していただいても構いませんが、任意です。されたら視聴しに行きます。
- Script を使用した動画は収益化して頂いて構いません。ただし、歌声ライブラリ・楽曲・キャラクター・素材など、その他の権利者のものについては、各自で規約をご確認ください。
- Script の利用によって発生したいかなる損害についても、作者は一切の責任を負いません。

### ソースの利用・再配布について
- `@Utamite.obj2`・`@Utamite.anm2`・`Utamite.mod2` とそのソースは、全て MIT License です。`LICENSE` と `THIRD_PARTY_NOTICES.txt` の著作権表示とライセンス文を残せば、改変・再配布ができます。
- `Utamite.mod2` には外部のライブラリ(nlohmann/json・pugixml・miniz・rapidyaml)を組み込んでいます。ライセンスは `THIRD_PARTY_NOTICES.txt` と `third_party/README.md` をご覧ください。
- Script を配布する時は `LICENSE` と `THIRD_PARTY_NOTICES.txt` も同梱してください。
- 改変して配布する場合も、`LICENSE`(甘井ふたば)と `THIRD_PARTY_NOTICES.txt`(ryderflyder 氏ほか)にある著作権表示とライセンス文は残してください。MIT License のままなら、`LICENSE` にご自身の著作権表示を1行足すだけで大丈夫です。別のライセンスにする場合は、例えば `LICENSE` の内容を `THIRD_PARTY_NOTICES.txt` の先頭に移して、`LICENSE` にご自身のライセンスを書く形にできます。


## 商標・免責
- 本スクリプトは個人が制作した非公式のものです。
- 各歌声合成ソフトの開発元・販売元、UtaViewer の作者、AviUtl2 の作者、PSDToolKit の作者とは一切関係ありません。本スクリプトについて、これらの方々へのお問い合わせはご遠慮ください。
- 「VOCALOID(ボーカロイド)」はヤマハ株式会社の登録商標です。
- 「Synthesizer V」は Dreamtonics 株式会社の商標または登録商標です。
- 「CeVIO」は株式会社フロンティアワークスの商標または登録商標です。
- 「VoiSona」は株式会社テクノスピーチの商標または登録商標です。
- その他、記載されている会社名・製品名・ソフトウェア名(UTAU、OpenUtau、NEUTRINO、MusicXML、AviUtl、PSDToolKit など)は、各社・各作者の商標、登録商標、または名称です。
- 各ソフトのプログラム本体の解析は行っておらず、ユーザーが保存したプロジェクトファイルを読み込むだけです。
- 本スクリプトを使用したことにより発生したいかなる損害についても、作者は一切の責任を負いません。


## ビルド方法
- Visual Studio 2026(MSVC)で `build.bat` を実行してください。`build.bat deploy` で `C:\ProgramData\aviutl2\Script\Utamite` へコピーまでします。
- AviUtl2 の SDK は同梱していません。別途入手して、`build.bat` と同じ場所の `aviutl2_sdk` フォルダに置くか、環境変数 `SDK` にそのフォルダを指定してください。
- フォルダの中身は以下の通りです。
  - src：`.mod2` のソースです。module.cpp(Lua との入り口)、parsers.cpp(各形式の解析)、render.cpp(描画とテーマ)、lipsync.cpp(口パク)
  - script：`@Utamite.obj2`・`@Utamite.anm2`
  - third_party：組み込んでいる外部のライブラリです。各ライブラリのライセンスのまま同梱しています。


## 連絡先
- [Twitter(現X)](https://x.com/Amai_28ftb)
  - 「報連相メッセージを送るならフォローしなきゃいけないかな？」って尻込みしなくても良いです。FF外からも常時受け付けています。
  - DM で連絡を取りたい際は一時的にフォローして頂き、こちらから DM へメッセージを送りますので、やり取りが終わりましたら解除して頂いて構いません。
- [その他SNS](https://linktr.ee/amai_28ftb)
  - Twitterやってねぇよという人は他の連絡手段を探してください。Twitter か Discord の DM が一番反応早いです。他は気づいたら返してます。
- [contact](https://forms.gle/j9dP1Lz6hVX8uhpV9)
  - 匿名で送りたい場合はこちらへどうぞ。非匿名でも受け付けています。要するにましゅまろ。気付くの遅くなったらごめんなさい。
- Discord
  - 各鯖に加入していますので、そこから Discord の DM に連絡頂いても構いません。
  - 基本的に @everyone と @here のを含め、通知を切って放置している為、基本的に気付きません。ご了承ください。甘井ふたば 宛にメンションを頂ければ何かしらのリアクションはすると思います。


## あとがき
Pull Requestする場合は Twitter か Discord の DM に一報頂ければ多分通します。
問題点があれば Issue 若しくは Twitter か Discord の DM に一報ください。
