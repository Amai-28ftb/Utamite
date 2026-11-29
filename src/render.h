// Utamite - 描画(Direct2D / DirectWrite)
// UtaViewer (https://github.com/ryder-flyder/utaviewer, MIT License, (c) 2026 ryderflyder) のピアノロールの描画を元にしています。
#pragma once
#include "model.h"
#include <string>
#include <vector>
#include <cstdint>

namespace uv {

struct Opts {
    // 見た目
    int preset = 0;          // 0 = 自動(PF の形式に合わせる)、1〜 = PresetNames()[i-1]
    // テーマ設定(〜風) の色(0xRRGGBB)
    bool custom = false;
    uint32_t cBg1 = 0x0a0c1a, cBg2 = 0x151a33, cGrid = 0x9aa6ff, cRowIn = 0x000000, cRowOut = 0x9aa6ff, cKeyW = 0xcfd3ec, cKeyB = 0x171a2e;
    uint32_t cText = 0xe8ebff, cPlay = 0xffffff, cHi = 0xffffff, cPitch = 0xffffff;
    double cRowInA = 0, cRowOutA = 6; // %
    std::vector<uint32_t> cPal;       // トラックの色
    bool cPalSet[6] = { false };       // トラックの色がテーマ設定にあるか(空欄 = PF の色、無ければテーマの色)
    int customBase = 0;                // テーマ設定が真似するエディタのテーマ(テーマ番号、0 = Default)
    uint32_t cAct = 0xffffff;          // 歌っているノートの枠
    bool cRowTint = false; uint32_t cRows[12] = { 0 }; double cRowsA = 100; // 音ごとの行の色(C〜B)
    // 発音前・発音中・発音後(0 / 1 / 2)の色: 0 以上 = その色(0xRRGGBB)、-1 = トラックの色、-2 = 初期値
    int64_t noteCol[3] = { -2, -2, -2 }; double noteBri[3] = { 0, 0, -45 }; // ノート: 色、明るさ(-100〜100)
    int64_t lineCol[3] = { -2, -2, -2 }; double lineBri[3] = { 0, 0, 0 };   // ピッチ線
    int64_t lyCol[3] = { -1, -1, -1 };                                       // ノートの歌詞(-1 = 自動)
    int64_t litCol = -1, progressCol = -1; double flashAmt = 70;             // 発音中を強調・進行を塗る の色(-1 = 自動)、フラッシュの明るさ(%)
    bool barLines = true; int beatDiv = -1;                                   // グリッド: 小節グリッド、小節内の線(0 = 無し / -1 = 自動 / n = n分音符)
    double lyricPx = 36;                                                      // 歌詞のサイズ(px、0 = 自動)
    int64_t markerCol = -2, particleCol = -2;                                // 再生箇所、パーティクル
    bool light = false;      // テーマの明るい版を使う(明るい版があるテーマのみ)
    // UTAU風のノートの枠: .ust のエンベロープを使うか、手動の台形(開始・終了のずれ(ミリ秒)と角度(度、0 = 垂直))
    bool envFromUst = false; double envStartMs = -20, envStartDeg = 15, envEndMs = 20, envEndDeg = 15;
    int bgMode = 0;          // 0 = 通常 / 1 = 透過 / 2 = グリーンバック
    bool presetFx = true;    // テーマの効果の値を使う
    // ノート
    bool highlight = true, flash = true, progress = true;
    double glow = 14; int glowColor = 0; // 0 = トラックの色 / 1 = 強調の色 / 2 = 白
    bool sparks = true, pulse = false;
    double noteH = 78, round = 20, outline = 0, dim = 45;
    // ピッチカーブ
    bool pitch = true; int pitchMode = 0; // 0 = 歌った所まで / 1 = なぞる / 2 = 全部 / 3 = 尾を引く
    int pitchColor = 0;      // 0 = テーマ / 1 = 色味 / 2 = トラックの色 / 3 = 白
    double pitchW = 8, lineGap = 0.35, trail = 1.4; bool head = true;
    int lineGapDiv = 8;      // n分音符より近いノートはつなぐ(0 = つながない)
    bool showPast = true, showCur = true, showPre = false;
    double pastFade = 64, preFade = 0; // %: 0 = 減衰しない、100 = すぐ消える
    int headShape = 0; double headSize = 5.5, headLine = 0; bool headMask = false;
    // ノートの歌詞
    bool lyrics = true, utauClean = true; int lyricMode = 1; // 0 = 自動 / 1 = ノートの中 / 2 = ノートの上
    double lyricSize = 100; std::wstring font = L"Yu Gothic UI"; int lyWeight = 0; // 0 = 自動
    int lyColorMode = 0;     // 歌詞の文字の色: 0 = 自動 / 1 = 白 / 2 = 黒 / 3 = lyColorC(テーマ設定の色が優先)
    bool pfColorFirst = true; // PF に保存されているトラックの色を、テーマ設定のトラックの色より優先する
    int lipCloseAt = 0;      // (口パク)口を閉じるタイミング: 0 = 前の発音の最後 / 1 = 次の発音の頭
    int lyColor = 0; uint32_t lyColorC = 0xffffff; double lyOut = 0; bool lyShadow = false;
    // ピアノロール
    bool rows = true, rowTint = true, keys = true, grid = true;
    double window = 6, playPos = 25, pad = 3; int gridDiv = 0; // 0 = 自動 / 1 / 2 / 4
    bool follow = false; double followSens = 3, followRows = 24;
    double range = 0;      // 表示する半音の数、0 = 曲全体が入る(+余白)
    int dimTarget = 1;       // (旧)
    int noteDimWhich = 1, lineDimWhich = 0; // 暗くする: 0 = しない / 1 = 再生後 / 2 = 再生前
    double noteDim = 45, lineDim = 45;      // %
    int lyricSource = 0;     // 0 = 歌詞 / 1 = 発音 / 2 = 歌詞[発音]
    int pColor = 1;          // パーティクルの色: 0 = テーマ / 1 = トラックの色(明るめ) / 2 = トラックの色 / 3 = 白
    int pShape = 0; double pSize = 3, pRate = 70, pFlow = 60; // パーティクル: 図形、サイズ(720p での px)、1秒の数、左向きの流速(px/秒)
    int onlyMask = 0;      // グロー用の描き直し: これだけを描く(1 = 再生バー、2 = パーティクル、4 = ピッチ線、8 = 再生箇所)
    int stateMode = 0;     // 0 = ノート全体が同じ状態 / 1 = 範囲の端で分ける
    double zoneBefore = 0, zoneAfter = 0; // (旧)
    double zoneNote = 0, zoneLine = 32;    // 「再生中」の範囲の幅(px、再生バーが中心)
    bool pageMode = false;  // 折り返す: ノートは止まったまま再生バーが進み、ページが切り替わる
    double pageBars = 0;     // 1ページの小節数(0 = 表示秒数)
    double pageSlide = 0;    // ページスライドの時間(秒)、0 = すぐ切り替える
    double scroll = 0;     // (旧)
    double followMargin = 20, followAhead = 0.8, followSmooth = 0.6; // ノートに追従: 追従余白(高さの%)、先読み(秒)、なめらかさ(秒)
    double rangePct = 100;  // 表示音域: 100 = 曲全体、1 = 1音
    double scrollPct = 0;    // 追従しない時の上下位置: 0 = 中央、-100 / 100 = 曲の一番下 / 一番上
    bool noteSplit = false, lineSplit = false;         // 再生バーの位置で分ける(false = ノート全体が同じ状態)
    bool showNotePast = true, showNoteCur = true, showNotePre = true;
    bool showPlayhead = true;
    double headAspect = 0;   // -100〜100(AviUtl と同じ: + = 細く、- = 平たく)
    uint32_t lyColorC2 = 0xffffff; // 指定した色(発音前後)
    int64_t lyOutC = -1;     // 縁取りの色、-1 = 自動
    int rowKey = 0;          // このキーの音階で行に色を付ける(0 = C … 11 = B)
    // 歌詞の枠(配布版では使っていない)
    bool lyrShow = false; int lyrPos = 0; // 0 = 右下 / 1 = 左下 / 2 = 下中央 / 3 = 右上 / 4 = 左上
    double lyrSize = 100; bool lyrKaraoke = true, lyrBox = true, lyrNext = false; int lyr2 = 0; // 0 = 無し / 1 = ローマ字
    int lbKStyle = 0; // 0 = 切り替え / 1 = スイープ / 2 = ポップ / 3 = 下線
    double lbPanelA = 80, lbUnsung = 62; std::wstring lbFont; int lbWeight = 650;
    int64_t lbSungC = -1, lbIdleC = -1, lbPanelC = -1; // 0xRRGGBB、-1 = テーマの色
    int lbLineMode = 0;      // 0 = 1行に1フレーズ / 1 = 発音毎に左端へスライド
    double lbGap = 0.7;      // これより長い休み(秒)で次の行にする
    int lbMaxNotes = 10;     // 1行に入るノートの数
    double lbWidth = 42;     // 枠の最大幅(画面の幅の%)
    bool lyrPrev = false;    // 前の行を表示
    int64_t lbPrevC = -1, lbNextC = -1; // 前の行・次の行の色(-1 = 自動)
    int lbSwitch = 0;        // 切り替え方法: 0 = 切り替え / 1 = 上にスライド / 2 = 下にスライド
    double lbX = 100;        // 横位置: 0 = 一番左、100 = 一番右(%)
    bool lbStay = false;     // ノートが無い所でも行を出したままにする
    double lbTrack = 0, lbLineGap = 0, lbTextPct = 100; // 字間・行間(720p での px)、枠に対する文字サイズ(%)
    // 歌詞アニメーション: 歌い始めに飛び上がり、歌っている間はふよふよ浮かび、歌い終わりに戻る
    int laTrack = -1;        // 歌詞アニメーションをかけるトラック(0始まり、-1 = 全部)
    int onlyTrack = -1;      // アニメーション効果の描き直し: このトラックだけ(0始まり、-1 = 全部)
    int64_t laColPre = -1, laColCur = 0xffffff, laColPost = -1; // 歌詞アニメーションの色: 発音前・発音中・発音後(-1 = 自動)
    double laDelay = 0.05;   // ウェーブ: 1つのノートの文字ごとの遅れ(秒)
    bool lyrAnim = false; double laZoom = 100; double laHeight = 24, laUp = 0.18, laFloatAmp = 4, laFloatPeriod = 1.2, laDown = 0.25;
    std::vector<float> laCurveUp, laCurveDown; // 動きの形 0〜1(空 = 標準の動き)
    // トラック
    std::vector<int> trackSel;              // 0始まり、空 = 全部
    std::vector<int64_t> trackColors;       // -1 = テーマの色
    int lyrTrack = -1;                      // -1 = 自動
    double bend = 2;
    bool estimate = true;               // エンジンのピッチを推定で補う(SV / VOCALOID)
};

const std::vector<std::string>& PresetNames();
// かな(ひらがな・カタカナ)をローマ字にする。それ以外の文字はそのまま
std::wstring ToRomaji(const std::wstring& text);

// T 秒の絵を dst に描く(ストレートアルファの RGBA、1行 = W*4 バイト)
bool RenderFrame(const Project& p, const Opts& o, double T, int W, int H, uint8_t* dst, std::string& err);
// 曲の長さ(秒、最後に少し余白を足す)
double ProjectDuration(const Project& p, const Opts& o);
void ReleaseRenderer();

// 歌詞表示(テキスト): 入力欄かファイルの歌詞を、1行ずつ表示する
//   "mm:ss 歌詞" で行の時間を指定、"|漢字<かんじ>" で漢字にルビを振る
struct TextLyrOpts {
    double x = 0, y = 0;     // 画像の中心から枠の中心までのずれ(px)
    int align = 1;           // 文字揃え: 0 = 左 / 1 = 中央 / 2 = 右
    double size = 40;        // 文字の大きさ(px)
    bool box = true; double boxA = 60; int64_t boxC = -1; // 枠を表示、枠の濃さ(%)、枠の色(-1 = 暗い色)
    int prev = 1, next = 1;  // 今の行の前・後に表示する行数
    int timing = 0;          // 表示タイミング: 0 = 行頭の mm:ss / 1 = 渡された番号(中間点)
    std::wstring font = L"Yu Gothic UI"; int weight = 600;
    int64_t textC = 0xffffff; double otherA = 50; // 文字の色、前後の行の濃さ(%)
    int skipBlank = 1;       // 中間点の時: この数以下の空行の並びは飛ばす(それより多ければ1行分)
    double track = 0, lineGap = 0, textPct = 100; // 字間・行間(px)、枠に対する文字サイズ(%)
    double decay = 0;       // 減衰量: 今の行から1行離れるごとに、この割合(%)ずつ薄くする
    int slide = 1; double slideT = 0.3; // 切り替え方法: 0 = 切り替え / 1 = 上にスライド、スライド時間(秒)
    double since = -1;       // 中間点の時: 今の区間に入ってからの秒数(-1 = 不明、スライドしない)
    double margin = 0;       // 枠の周りの余白(px、グローの光が切れないように)
    bool onlyCur = false;    // 今の行だけを描く(枠なし): グローの元にする
};
// 歌詞表示(テキスト) を dst の上に描く(ストレートアルファの RGBA、1行 = W*4 バイト)。T = 時間(秒)、index = 区間の番号(中間点の時)
// dst = nullptr の時は、枠が入る画像の大きさ(needW / needH)を測るだけ
bool RenderTextLyrics(const std::wstring& text, const TextLyrOpts& o, double T, int index, int W, int H, uint8_t* dst, std::string& err, int* needW = nullptr, int* needH = nullptr);
// 確認用: T 秒の「ノートに追従」の中心(半音)
double FollowCenter(const Project& p, const Opts& o, double T);

} // namespace uv
