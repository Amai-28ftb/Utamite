// Utamite - ピアノロールの描画(Direct2D / DirectWrite)
// UtaViewer (https://github.com/ryder-flyder/utaviewer, MIT License, (c) 2026 ryderflyder) のピアノロールの描画を元にしています。
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <wrl/client.h>
#include "render.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_map>

using Microsoft::WRL::ComPtr;

namespace uv {

static const double kPi2 = 6.283185307179586;
// v を a〜b の範囲に収める
static double Clamp(double v, double a, double b) { return std::max(a, std::min(b, v)); }

// ================================================================== 色
struct RGB { double r = 0, g = 0, b = 0; };
// "#RRGGBB" の文字列を色にする
static RGB HexColor(const char* s) {
    if (*s == '#') s++;
    unsigned v = strtoul(s, nullptr, 16);
    return { double((v >> 16) & 255), double((v >> 8) & 255), double(v & 255) };
}
// 0xRRGGBB の数値を色にする
static RGB FromColorCode(uint32_t v) { return { double((v >> 16) & 255), double((v >> 8) & 255), double(v & 255) }; }
// 色 a と色 b を t(0〜1)の割合で混ぜる
static RGB MixColor(RGB a, RGB b, double t) { return { std::round(a.r + (b.r - a.r) * t), std::round(a.g + (b.g - a.g) * t), std::round(a.b + (b.b - a.b) * t) }; }
// 色の明るさ(0〜1)
static double Luminance(RGB c) { return (0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b) / 255; }
// 色を HSL(色相・彩度・明度)に分解する
static void HslOf(RGB c, double& h, double& sat, double& l) {
    double r = c.r / 255, g = c.g / 255, b = c.b / 255, mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
    l = (mx + mn) / 2; h = 0; sat = 0;
    if (mx != mn) {
        double d = mx - mn; sat = l > 0.5 ? d / (2 - mx - mn) : d / (mx + mn);
        h = mx == r ? (g - b) / d + (g < b ? 6 : 0) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4; h *= 60;
    }
}
// HSL(色相・彩度・明度)を色にする
static RGB HslToRgb(double h, double sat, double l) {
    h = fmod(fmod(h, 360) + 360, 360); sat = Clamp(sat, 0, 1); l = Clamp(l, 0, 1);
    double k = sat * std::min(l, 1 - l);
    auto f = [&](double n) { double t = fmod(n + h / 30, 12); return l - k * std::max(-1.0, std::min({ t - 3, 9 - t, 1.0 })); };
    return { std::round(f(0) * 255), std::round(f(8) * 255), std::round(f(4) * 255) };
}
// 明るい背景でも見えるように、色の彩度と明度を整える
static RGB ForLight(RGB x) { double h, s, l; HslOf(x, h, s, l); return HslToRgb(h, std::max(s, 0.6), Clamp(l, 0.4, h > 38 && h < 75 ? 0.5 : h >= 75 && h < 170 ? 0.44 : 0.57)); }
// 明るい背景用に、色の明度を l にそろえる(彩度は sat、-1 なら元のまま)
static RGB ForLightMix(RGB x, double l, double sat = -1) { double h, s0, l0; HslOf(x, h, s0, l0); return HslToRgb(h, sat < 0 ? std::max(s0, 0.6) : sat, l < 0.5 && h > 20 && h < 75 ? l + 0.08 : l); }

// ================================================================== テーマ
struct FxO {
    std::optional<double> glow, round, noteH, outline, pitchW, dim;
    std::optional<bool> sparks; std::optional<int> pitchMode;
};
struct Theme {
    RGB bg1, bg2, grid, rowW; double rowWA = 0; RGB rowB; double rowBA = 0.06;
    bool hasRows = false; RGB rows[12]; double rowTintA = 1;
    RGB keyW, keyB, fg, play, hi, act;
    bool hasPitch = false; RGB pitch; bool hasEdge = false; RGB edge;
    std::vector<RGB> palette; FxO fx;
    int noteStyle = 0; // ノートの描き方: 0 = 角丸の四角 / 1 = UTAU風(下側の線 + 斜めの細い枠)
};
struct PresetDef { std::string name; Theme t; bool hasAlt = false; Theme alt; };

// 見せる用の効果の値(グロー・パーティクル・角丸など)
static FxO ShowEffects() { FxO f; f.glow = 14; f.sparks = true; f.round = 20; f.noteH = 78; f.outline = 0; f.pitchMode = 0; f.pitchW = 3; return f; }
// "#RRGGBB" の並びを色の配列にする
static std::vector<RGB> Palette(std::initializer_list<const char*> l) { std::vector<RGB> v; for (auto s : l) v.push_back(HexColor(s)); return v; }

// テーマの一覧を作る(エディタ風・Black / White)
static std::vector<PresetDef> BuildPresets() {
    std::vector<PresetDef> out;
    Theme D;
    D.bg1 = HexColor("#0a0c1a"); D.bg2 = HexColor("#151a33"); D.grid = HexColor("#9aa6ff"); D.rowW = HexColor("#000000"); D.rowWA = 0; D.rowB = HexColor("#9aa6ff"); D.rowBA = 0.06;
    D.keyW = HexColor("#cfd3ec"); D.keyB = HexColor("#171a2e"); D.fg = HexColor("#e8ebff"); D.play = HexColor("#ffffff"); D.hi = HexColor("#ffffff"); D.act = HexColor("#ffffff");
    D.palette = Palette({ "#7c8cff", "#ff7aa8", "#5ee0c1", "#ffc65c", "#b58cff", "#6fd0ff" });
    out.push_back({ "Default", D });
    auto editor = [&](const char* name, const char* bg1, const char* bg2, const char* grid, const char* rowW, double rowWA, const char* rowB, double rowBA,
        const char* keyW, const char* keyB, const char* fg, const char* play, const char* hi, const char* act, const char* pitch, const char* edge,
        std::vector<RGB> palette, double glow, bool sparks, double round, double noteH, double outline, int pitchMode, double pitchW, double dim) -> Theme& {
        Theme t; t.bg1 = HexColor(bg1); t.bg2 = HexColor(bg2); t.grid = HexColor(grid); t.rowW = HexColor(rowW); t.rowWA = rowWA; t.rowB = HexColor(rowB); t.rowBA = rowBA;
        t.keyW = HexColor(keyW); t.keyB = HexColor(keyB); t.fg = HexColor(fg); t.play = HexColor(play); t.hi = HexColor(hi); t.act = HexColor(act);
        if (*pitch) { t.hasPitch = true; t.pitch = HexColor(pitch); }
        if (*edge) { t.hasEdge = true; t.edge = HexColor(edge); }
        t.palette = palette;
        t.fx.glow = glow; t.fx.sparks = sparks; t.fx.round = round; t.fx.noteH = noteH; t.fx.outline = outline; t.fx.pitchMode = pitchMode; t.fx.pitchW = pitchW; t.fx.dim = dim;
        out.push_back({ name, t }); return out.back().t;
    };
    editor("VOCALOID 4", "#c9c9c9", "#c2c2c2", "#555555", "#d3d3d3", 1, "#b6b6b6", 1, "#f4f4f4", "#1b1b1b", "#1a1a1a", "#1fc4dd", "#f6ffd2", "#0b7480", "#e8641e", "#788f14",
        Palette({ "#0097f6", "#00b146", "#a5172f", "#ff1665", "#ce5f8d", "#b621b5", "#3250b9", "#009788", "#005b2b", "#9dc11a", "#d8c223", "#ff9a00", "#ff5a1c", "#855446", "#c046e1", "#919191" }), 0, false, 0, 86, 1.5, 1, 1.6, 30);
    editor("VOCALOID 6", "#18181b", "#141416", "#74748a", "#202024", 1, "#101012", 1, "#e8e8ec", "#0d0d0f", "#f2f2f6", "#ffffff", "#ffd9e6", "#ffb0c9", "#e0a850", "#ea6b92",
        Palette({ "#0097f6", "#00b146", "#a5172f", "#ff1665", "#ce5f8d", "#b621b5", "#3250b9", "#009788", "#005b2b", "#9dc11a", "#d8c223", "#ff9a00", "#ff5a1c", "#855446", "#c046e1", "#919191" }), 0, false, 3, 86, 1.5, 1, 1.6, 35);
    editor("Synthesizer V", "#2a2b2e", "#252629", "#8a8c94", "#2e2f33", 1, "#232427", 1, "#c8c8cc", "#26272a", "#ececf0", "#ececf0", "#e8ffc4", "#ffffff", "#ececf0", "",
        Palette({ "#79b52f", "#d24e4e", "#4aa3d8", "#e0a93a", "#a77be0", "#3fc0a8" }), 0, false, 12, 88, 0, 1, 1.5, 35);
    {
        Theme& t = editor("CeVIO AI", "#2b2b2b", "#262626", "#101010", "#4e4e4e", 1, "#4e4e4e", 1, "#ffffff", "#2a2a2a", "#f4f4f4", "#ffffff", "#fffbd0", "#ffffff", "#ff6a2a", "#b3a817",
            Palette({ "#f2e432", "#ff8f4a", "#7fd6ff", "#9ee07a", "#e68fd0", "#c9b6ff" }), 0, false, 0, 96, 1, 1, 2, 30);
        const char* rows[12] = { "#6f93cf", "#4e4e4e", "#7ba37a", "#4e4e4e", "#b1a85f", "#b88b5d", "#4e4e4e", "#c88583", "#4e4e4e", "#8266a8", "#4e4e4e", "#5b67ab" };
        t.hasRows = true; for (int i = 0; i < 12; i++) t.rows[i] = HexColor(rows[i]); t.rowTintA = 1;
    }
    {
        Theme& t = editor("VoiSona", "#0d0e13", "#0b0c10", "#c8c8d4", "#000000", 0, "#000000", 0.35, "#fafafa", "#101114", "#f2f2f6", "#f7931e", "#fff0d0", "#ffffff", "#ffe0a8", "",
            Palette({ "#ff9a1f", "#4ad0c0", "#7aa2ff", "#ff7aa8", "#b69cff", "#9be07a" }), 0, false, 6, 94, 0, 1, 1.8, 35);
        const char* rows[12] = { "#c98a8a", "#14151b", "#6fa06f", "#14151b", "#5a8fb0", "#9a7ac0", "#14151b", "#b06a8a", "#14151b", "#7a6ac0", "#14151b", "#6a9a9a" };
        t.hasRows = true; for (int i = 0; i < 12; i++) t.rows[i] = HexColor(rows[i]); t.rowTintA = 0.34;
    }
    editor("OpenUtau", "#ffffff", "#f7f7f9", "#8d8d9a", "#fbfbfc", 1, "#ececf0", 1, "#ffffff", "#ff4f8b", "#2a2a33", "#6c6c7a", "#d6ecff", "#0f5fa8", "#ff3d7f", "",
        Palette({ "#F06292", "#EF5350", "#FF8A65", "#FBC02D", "#CDDC39", "#66BB6A", "#4FC3F7", "#4EA6EA", "#BA68C8", "#E91E63", "#D32F2F", "#FF5722", "#FF8F00", "#AFB42B", "#2E7D32", "#1976D2", "#3949AB", "#7B1FA2" }), 0, false, 6, 88, 0, 1, 1.6, 25);
    editor("UTAU", "#ffffff", "#ffffff", "#9020d0", "#ffffff", 1, "#dcdcdc", 1, "#ffffff", "#3a3a3a", "#000000", "#ff3030", "#d0f0ff", "#0090d0", "#2828ff", "",
        Palette({ "#1eb4f0", "#f05a8c", "#5ac85a", "#f0a030", "#a070e0", "#30c0b0" }), 0, false, 0, 60, 0, 1, 1.2, 25).noteStyle = 1;

    const RGB W = HexColor("#ffffff"), K = HexColor("#000000");
    auto darkPalette = [&](RGB c, RGB p, RGB a) { return std::vector<RGB>{ c, p, a, MixColor(c, W, 0.6), MixColor(c, K, 0.35), W }; };
    auto lightPalette = [&](RGB c, RGB p, RGB a) { return std::vector<RGB>{ ForLight(c), ForLight(p), ForLight(a), ForLightMix(c, 0.76), ForLightMix(c, 0.3), HexColor("#24242c") }; };
    const char* COL[][2] = { { "Mono", "" }, { "Red", "#ff4d5e" }, { "Orange", "#ff8a3d" }, { "Yellow", "#ffd23f" }, { "Green", "#4fd88a" }, { "Teal", "#2fd4c0" },
        { "Cyan", "#3fc8ff" }, { "Blue", "#5b86ff" }, { "Violet", "#9b7bff" }, { "Pink", "#ff6fae" } };
    std::vector<PresetDef> whites;
    for (auto& cc : COL) {
        bool has = *cc[1] != 0; RGB c = has ? HexColor(cc[1]) : RGB{};
        FxO slim = ShowEffects(); slim.glow = 8; slim.round = 14;
        std::vector<RGB> darkP, lightP; RGB a = has ? c : HexColor("#e6e6ea");
        if (has) { double h, s, l; HslOf(c, h, s, l); RGB p = HslToRgb(h + 32, s, l), q = HslToRgb(h - 32, s, l); darkP = darkPalette(c, p, q); lightP = lightPalette(c, p, q); }
        else { darkP = Palette({ "#f2f2f5", "#a8a8b2", "#7c7c86", "#d6d6dc", "#4a4a52", "#ffffff" }); lightP = Palette({ "#24242c", "#5c5c66", "#8c8c96", "#44444c", "#16161c", "#24242c" }); }
        Theme b = D;
        b.bg1 = HexColor("#08080a"); b.bg2 = HexColor("#131317"); b.grid = HexColor("#8a8a94"); b.rowW = K; b.rowWA = 0; b.rowB = W; b.rowBA = 0.045; b.keyW = HexColor("#e8e8ec"); b.keyB = HexColor("#0a0a0c");
        b.fg = HexColor("#f1f1f4"); b.play = MixColor(a, W, 0.35); b.hi = MixColor(a, W, 0.75); b.act = MixColor(a, W, 0.55); b.palette = darkP; b.fx = slim;
        out.push_back({ std::string("Black ") + cc[0], b });
        Theme w = D;
        w.bg1 = W; w.bg2 = HexColor("#f3f3f6"); w.grid = HexColor("#8a8a96"); w.rowW = W; w.rowWA = 1; w.rowB = K; w.rowBA = 0.04; w.keyW = W; w.keyB = HexColor("#1b1b22"); w.fg = HexColor("#14141a");
        w.play = has ? ForLightMix(c, 0.38) : HexColor("#24242c"); w.hi = has ? ForLightMix(c, 0.4) : HexColor("#16161c"); w.act = has ? ForLightMix(c, 0.34) : HexColor("#24242c");
        w.palette = lightP; w.fx = slim; w.fx.glow = 3;
        whites.push_back({ std::string("White ") + cc[0], w });
    }
    for (auto& w : whites) out.push_back(w);
    return out;
}
static const std::vector<PresetDef>& presets() { static std::vector<PresetDef> p = BuildPresets(); return p; }
// テーマの名前の一覧
const std::vector<std::string>& PresetNames() {
    static std::vector<std::string> n = [] { std::vector<std::string> r; for (auto& p : presets()) r.push_back(p.name); return r; }();
    return n;
}
static const Theme& themeFor(const Project& p, const Opts& o) {
    auto& ps = presets();
    if (o.custom) {
        static Theme t;
        auto C = [](uint32_t v) { return RGB{ (double)((v >> 16) & 255), (double)((v >> 8) & 255), (double)(v & 255) }; };
        t = (o.customBase > 0 && o.customBase <= (int)ps.size()) ? ps[o.customBase - 1].t : ps[0].t; // テーマ設定が真似するエディタ
        t.bg1 = C(o.cBg1); t.bg2 = C(o.cBg2); t.grid = C(o.cGrid);
        t.rowW = C(o.cRowIn); t.rowWA = Clamp(o.cRowInA / 100, 0, 1); t.rowB = C(o.cRowOut); t.rowBA = Clamp(o.cRowOutA / 100, 0, 1);
        t.keyW = C(o.cKeyW); t.keyB = C(o.cKeyB); t.fg = C(o.cText); t.play = C(o.cPlay); t.hi = C(o.cHi); t.act = C(o.cAct);
        t.hasPitch = true; t.pitch = C(o.cPitch);
        // 音ごとの行の色(CeVIO / VoiSona 風)
        t.hasRows = o.cRowTint; for (int i = 0; i < 12; i++) t.rows[i] = C(o.cRows[i]); t.rowTintA = Clamp(o.cRowsA / 100, 0, 1);
        for (size_t i = 0; i < o.cPal.size() && i < 6; i++) if (o.cPalSet[i]) { if (t.palette.size() <= i) t.palette.resize(i + 1); t.palette[i] = C(o.cPal[i]); }
        return t;
    }
    const PresetDef* d = nullptr;
    if (o.preset > 0 && o.preset <= (int)ps.size()) d = &ps[o.preset - 1];
    else {
        static const std::map<std::string, std::string> FMT{ {"USTX","OpenUtau"},{"UST","OpenUtau"},{"SVP","Synthesizer V"},{"VSQ","VOCALOID 4"},{"VSQX","VOCALOID 4"},
            {"VPR","VOCALOID 6"},{"VPRX","VOCALOID 6"},{"CCS","CeVIO AI"},{"TSSLN","VoiSona"} };
        auto it = FMT.find(p.fmt); std::string name = it == FMT.end() ? "Default" : it->second;
        for (auto& x : ps) if (x.name == name) { d = &x; break; }
        if (!d) d = &ps[0];
    }
    return (o.light && d->hasAlt) ? d->alt : d->t;
}

// ================================================================== 描く前の準備(PF ごとに1回)
// ピッチ線: x = 曲の時間(秒)、y = 音の高さ(半音)、b = 1 は線の切れ目
struct Line { std::vector<double> x; std::vector<float> y; std::vector<uint8_t> b; };
struct PTrack { std::vector<Note> notes; Line line; int index = 0; bool on = true; };
struct LyrTok { std::wstring text; double t; bool gap; };
struct LyrLine { double t0, t1; std::vector<LyrTok> tokens; std::wstring join; };
struct Prepared {
    const Project* p = nullptr; uint64_t serial = 0; bool utauClean = true; double gap = -1; std::vector<int> sel; int lyrTrack = -2;
    std::vector<PTrack> tracks; std::vector<LyrLine> lines; int lyrIdx = -1;
    int lo = 60, hi = 72; double pad = -1;
    double lbGap = -1; int lbMax = -1;
};

// gapDiv: gapDiv分音符より近いノートはつなぐ(0 = つながない)
static Line TrackLine(const std::vector<Note>& notes, int gapDiv, const TempoMap& tm) {
    std::vector<double> X; std::vector<float> Y; std::vector<uint8_t> B;
    bool hasPe = false; double pe = 0; size_t runStart = 0;
    auto close = [&](double a, double b) {
        if (gapDiv <= 0) return false;
        if (tm.valid()) return tm.s2t(b) - tm.s2t(a) <= tm.res * 4.0 / gapDiv + 1e-6;
        return b - a <= 2.0 / gapDiv + 1e-9; // 120 BPM
    };
    for (auto& n : notes) {
        if (n.rest) { hasPe = false; continue; }
        const Curve& q = n.curve; double s = !q.empty() ? q.a : n.t0 - 0.03;
        bool joined = hasPe && close(pe, n.t0);
        if (joined) {
            bool hasL = false; double lx = 0; float ly = 0;
            while (X.size() > runStart + 1 && X.back() >= s) { lx = X.back(); ly = Y.back(); X.pop_back(); Y.pop_back(); B.pop_back(); hasL = true; }
            if (hasL && X.back() < s) {
                double x0 = X.back(); float y0 = Y.back(); double d = lx - x0; if (d == 0) d = 1e-9; double f = (s - x0) / d;
                X.push_back(s); Y.push_back((float)(y0 + (ly - y0) * f)); B.push_back(0);
            }
        } else runStart = X.size();
        size_t first = X.size();
        if (!q.empty()) {
            for (size_t k = 0; k < q.v.size(); k++) {
                double tt = std::min(q.a + k * q.step, n.t1);
                if (joined && tt < s + 0.02 && tt < n.t0) continue;
                X.push_back(tt); Y.push_back(q.v[k]); B.push_back(0);
                if (tt >= n.t1) break;
            }
        } else { X.push_back(n.t0); X.push_back(n.t1); Y.push_back((float)n.pitch); Y.push_back((float)n.pitch); B.push_back(0); B.push_back(0); }
        if (!joined && first < B.size()) B[first] = 1;
        pe = n.t1; hasPe = true;
    }
    return { std::move(X), std::move(Y), std::move(B) };
}
// ピッチ線の t 秒の高さ(線が無ければ false)
static bool LineAt(const Line& ln, double t, double& out) {
    auto& X = ln.x; size_t n = X.size(); if (!n || t < X[0] || t > X[n - 1]) return false;
    size_t lo = 0, hi = n - 1; while (hi - lo > 1) { size_t m = (lo + hi) >> 1; if (X[m] <= t) lo = m; else hi = m; }
    if (lo == hi) { out = ln.y[lo]; return true; }
    if (ln.b[hi]) { if (t - X[lo] < X[hi] - t) { out = ln.y[lo]; return true; } return false; }
    double d = X[hi] - X[lo]; if (d == 0) d = 1e-9;
    out = ln.y[lo] + (ln.y[hi] - ln.y[lo]) * Clamp((t - X[lo]) / d, 0, 1); return true;
}
// ノートの t 秒の音の高さ(ピッチカーブが無ければノートの高さ)
static double CurveAt(const Note& n, double t) {
    const Curve& q = n.curve; if (q.empty()) return n.pitch;
    double f = (t - q.a) / q.step; long long i = (long long)Clamp(floor(f), 0, (double)q.v.size() - 1); size_t j = std::min((size_t)i + 1, q.v.size() - 1);
    return q.v[i] + (q.v[j] - q.v[i]) * Clamp(f - i, 0, 1);
}

// 歌詞(lyrics.js の移植)
static bool IsCjk(wchar_t c) { return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xFF66 && c <= 0xFF9F); }
// 文字列に日本語(漢字・かな)が入っているか
static bool HasCjk(const std::wstring& s) { for (auto c : s) if (IsCjk(c)) return true; return false; }
// gap 秒より長い休みか、maxNotes 個のノートで行を区切る
static std::vector<LyrLine> BuildLyricLines(const std::vector<Note>& notes0, double gap, int maxNotes) {
    struct N { double t0, t1; std::wstring ly; bool conn; };
    std::vector<N> notes;
    for (auto& n : notes0) if (!n.rest) {
        std::wstring w = FromUtf8(n.lyric); size_t a = 0, b = w.size(); while (a < b && iswspace(w[a])) a++; while (b > a && iswspace(w[b - 1])) b--;
        notes.push_back({ n.t0, n.t1, w.substr(a, b - a), n.conn });
    }
    std::stable_sort(notes.begin(), notes.end(), [](auto& a, auto& b) { return a.t0 < b.t0; });
    struct Syl { std::wstring text; double t0, t1; };
    struct Ph { double t0, t1; std::vector<Syl> syl; int count; };
    std::vector<Ph> out; double last = -1e9; bool hasCur = false;
    for (auto& n : notes) {
        if (n.conn) continue;
        if (!hasCur || n.t0 - last > gap || out.back().count >= std::max(1, maxNotes)) { out.push_back({ n.t0, n.t1, {}, 0 }); hasCur = true; }
        Ph& cur = out.back(); cur.count++; cur.t1 = std::max(cur.t1, n.t1); last = std::max(last, n.t1);
        if (n.ly.empty()) continue;
        if (n.ly.size() == 1 && wcschr(L"+-ー~", n.ly[0])) { if (!cur.syl.empty()) cur.syl.back().t1 = n.t1; continue; }
        cur.syl.push_back({ n.ly, n.t0, n.t1 });
    }
    std::vector<LyrLine> lines;
    for (auto& p : out) {
        if (p.syl.empty()) continue;
        LyrLine L{ p.t0, p.t1, {}, L"" }; bool cjk = false;
        for (auto& s : p.syl) { L.tokens.push_back({ s.text, s.t0, false }); if (HasCjk(s.text)) cjk = true; }
        L.join = cjk ? L"" : L" ";
        lines.push_back(std::move(L));
    }
    return lines;
}
// T 秒に表示する行
//   行は始まる lead 秒前に出すが、前の行を最後まで歌い終わる前には出さない
//   (行の最後の音が必ず見えるように)。長い休みでは hold 秒後に消える
//   joined = 前の行から直接切り替わった(フェードしない)、sw = 切り替わった時刻
struct CurLine { const LyrLine* line; const LyrLine* prev; const LyrLine* next; double alpha; int idx; double sw; bool joined; };
//   stay = ノートが無い所でも行を出したままにする(最初の行より前は最初の行、休みの間は直前の行)
static bool CurrentLyricLine(const std::vector<LyrLine>& lines, double T, CurLine& r, bool stay = false) {
    const double lead = 0.35, hold = 0.9;
    auto swAt = [&](int k) { double s = lines[k].t0 - lead; if (k > 0) s = std::min(lines[k].t0, std::max(s, lines[k - 1].t1)); return s; };
    int i = -1;
    for (int k = 0; k < (int)lines.size(); k++) { if (swAt(k) <= T) i = k; else break; }
    if (i < 0) { if (!stay || lines.empty()) return false; i = 0; }
    const LyrLine& L = lines[i];
    const LyrLine* next = i + 1 < (int)lines.size() ? &lines[i + 1] : nullptr;
    const LyrLine* prev = i > 0 ? &lines[i - 1] : nullptr;
    double sw = swAt(i);
    bool joined = prev && sw <= prev->t1 + hold;                        // 前の行がまだ表示されていた
    bool keep = next && swAt(i + 1) <= L.t1 + hold;                      // 次の行に直接切り替わる
    if (stay) { r = { &L, prev, next, 1.0, i, sw, prev != nullptr }; return true; }
    if (!keep && T > L.t1 + hold) return false;
    double a = 1;
    if (!joined && T < L.t0) a = std::max(0.0, 1 - (L.t0 - T) / lead);
    else if (!keep && T > L.t1) a = std::max(0.0, 1 - (T - L.t1) / hold);
    r = { &L, prev, next, a, i, sw, joined }; return true;
}
// かな(ひらがな・カタカナ)をローマ字にする。それ以外の文字はそのまま
std::wstring ToRomaji(const std::wstring& text) {
    static std::unordered_map<wchar_t, std::wstring> KANA; static std::map<std::wstring, std::wstring> DIG;
    if (KANA.empty()) {
        const wchar_t* k = L"あa いi うu えe おo かka きki くku けke こko さsa しshi すsu せse そso たta ちchi つtsu てte とto なna にni ぬnu ねne のno はha ひhi ふfu へhe ほho まma みmi むmu めme もmo やya ゆyu よyo らra りri るru れre ろro わwa をo んn がga ぎgi ぐgu げge ごgo ざza じji ずzu ぜze ぞzo だda ぢji づzu でde どdo ばba びbi ぶbu べbe ぼbo ぱpa ぴpi ぷpu ぺpe ぽpo ゔvu ぁa ぃi ぅu ぇe ぉo";
        std::wstring s(k), w; size_t p = 0;
        while (p <= s.size()) { size_t q = s.find(L' ', p); if (q == std::wstring::npos) q = s.size(); w = s.substr(p, q - p); if (w.size() > 1) KANA[w[0]] = w.substr(1); p = q + 1; }
        const wchar_t* d = L"きゃkya きゅkyu きょkyo しゃsha しゅshu しょsho ちゃcha ちゅchu ちょcho にゃnya にゅnyu にょnyo ひゃhya ひゅhyu ひょhyo みゃmya みゅmyu みょmyo りゃrya りゅryu りょryo ぎゃgya ぎゅgyu ぎょgyo じゃja じゅju じょjo びゃbya びゅbyu びょbyo ぴゃpya ぴゅpyu ぴょpyo ふぁfa ふぃfi ふぇfe ふぉfo てぃti でぃdi うぃwi うぇwe うぉwo ゔぁva ゔぃvi ゔぇve ゔぉvo しぇshe じぇje ちぇche";
        s = d; p = 0;
        while (p <= s.size()) { size_t q = s.find(L' ', p); if (q == std::wstring::npos) q = s.size(); w = s.substr(p, q - p); if (w.size() > 2) DIG[w.substr(0, 2)] = w.substr(2); p = q + 1; }
    }
    std::wstring s; for (auto c : text) s += (c >= 0x30A1 && c <= 0x30F6) ? (wchar_t)(c - 0x60) : c;
    std::wstring out; bool dbl = false;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L'っ') { dbl = true; continue; }
        if (c == L'ー') { out += L'-'; continue; }
        std::wstring r; bool found = false;
        if (i + 1 < s.size()) { auto it = DIG.find(s.substr(i, 2)); if (it != DIG.end()) { r = it->second; found = true; i++; } }
        if (!found) { auto it = KANA.find(c); if (it != KANA.end()) { r = it->second; found = true; } }
        if (!found) { out += c; dbl = false; continue; }
        if (dbl && !r.empty() && r[0] >= L'a' && r[0] <= L'z' && r[0] != L'n') r = std::wstring(1, r[0] == L'c' ? L't' : r[0]) + r;
        dbl = false; out += r;
    }
    return out;
}

// PF ごとに1回だけする準備(表示するトラック、ピッチ線、歌詞の行、音域)
static void Prepare(Prepared& pr, const Project& p, const Opts& o) {
    bool same = pr.p == &p && pr.serial == p.serial && pr.utauClean == o.utauClean && pr.gap == o.lineGapDiv && pr.sel == o.trackSel && pr.lyrTrack == o.lyrTrack && pr.pad == o.pad
        && pr.lbGap == o.lbGap && pr.lbMax == o.lbMaxNotes;
    if (same) return;
    pr.p = &p; pr.serial = p.serial; pr.utauClean = o.utauClean; pr.gap = o.lineGapDiv; pr.sel = o.trackSel; pr.lyrTrack = o.lyrTrack; pr.pad = o.pad;
    pr.lbGap = o.lbGap; pr.lbMax = o.lbMaxNotes;
    pr.tracks.clear();
    for (size_t i = 0; i < p.tracks.size(); i++) {
        PTrack t; t.index = (int)i; t.notes = p.tracks[i].notes;
        t.on = o.trackSel.empty() || std::find(o.trackSel.begin(), o.trackSel.end(), (int)i) != o.trackSel.end();
        for (auto& n : t.notes) if (n.hasU) {
            if (o.utauClean) { n.lyric = n.uk.t; n.rest = n.uk.k == "rest"; n.conn = n.uk.k == "conn"; }
            else { n.lyric = n.uOld; n.rest = n.uOldRest; n.conn = false; }
        }
        t.line = TrackLine(t.notes, o.lineGapDiv, p.tm);
        pr.tracks.push_back(std::move(t));
    }
    // 音域
    double lo = 127, hi = 0;
    for (auto& t : pr.tracks) if (t.on) for (auto& n : t.notes) { lo = std::min(lo, n.pitch); hi = std::max(hi, n.pitch); }
    if (lo > hi) { lo = 60; hi = 72; }
    int L = (int)floor(lo) - (int)o.pad, H = (int)ceil(hi) + (int)o.pad;
    while (H - L < 11) { H++; if (H - L < 11) L--; }
    pr.lo = L; pr.hi = H;
    // 歌詞のトラック
    int best = -1;
    if (o.lyrTrack >= 0 && o.lyrTrack < (int)pr.tracks.size() && pr.tracks[o.lyrTrack].on) best = o.lyrTrack;
    else {
        int bc = 0;
        for (auto& t : pr.tracks) { if (!t.on) continue; int c = 0; for (auto& n : t.notes) if (!n.rest && !n.lyric.empty()) c++; if (c > bc) { bc = c; best = t.index; } }
    }
    pr.lyrIdx = best;
    pr.lines = best >= 0 ? BuildLyricLines(pr.tracks[best].notes, o.lbGap, o.lbMaxNotes) : std::vector<LyrLine>{};
}

// 曲の長さ(秒、最後に少し余白を足す)
double ProjectDuration(const Project& p, const Opts& o) {
    double end = 0; bool any = false;
    for (size_t i = 0; i < p.tracks.size(); i++) {
        if (!o.trackSel.empty() && std::find(o.trackSel.begin(), o.trackSel.end(), (int)i) == o.trackSel.end()) continue;
        for (auto& n : p.tracks[i].notes) { end = std::max(end, n.t1); any = true; }
    }
    return std::max(3.0, any ? end + 1.5 : 8.0);
}

// ================================================================== Direct2D のデバイス
struct Dev {
    ComPtr<ID3D11Device> d3d; ComPtr<ID2D1Factory1> fac; ComPtr<ID2D1Device> dev; ComPtr<ID2D1DeviceContext> dc; ComPtr<IDWriteFactory> dw;
    ComPtr<ID2D1Bitmap1> target, layA, layB, readback; int W = 0, H = 0;
    ComPtr<ID2D1Effect> blur; ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> sButt, sRound;
    std::map<std::tuple<std::wstring, int, int, bool>, ComPtr<IDWriteTextFormat>> fmts;
    bool ok = false;
    void reset() { *this = Dev(); }
    bool init(std::string& err) {
        if (ok) return true;
        D3D_FEATURE_LEVEL fl[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, fl, 4, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
        if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, fl, 4, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
        if (FAILED(hr)) { err = "Direct3D 11 のデバイスの作成(D3D11CreateDevice)に失敗しました"; return false; }
        D2D1_FACTORY_OPTIONS fo{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), &fo, (void**)fac.GetAddressOf()))) { err = "Direct2D の初期化(D2D1CreateFactory)に失敗しました"; return false; }
        ComPtr<IDXGIDevice> dx; d3d.As(&dx);
        if (FAILED(fac->CreateDevice(dx.Get(), &dev))) { err = "Direct2D のデバイスの作成(ID2D1Factory1::CreateDevice)に失敗しました"; return false; }
        if (FAILED(dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc))) { err = "Direct2D の描画先の作成(CreateDeviceContext)に失敗しました"; return false; }
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)dw.GetAddressOf()))) { err = "DirectWrite の初期化(DWriteCreateFactory)に失敗しました"; return false; }
        dc->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
        dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        dc->CreateEffect(CLSID_D2D1GaussianBlur, &blur);
        if (blur) blur->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_SOFT);
        dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush);
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND);
        fac->CreateStrokeStyle(sp, nullptr, 0, &sButt);
        sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        fac->CreateStrokeStyle(sp, nullptr, 0, &sRound);
        ok = true; return true;
    }
    bool size(int w, int h, std::string& err) {
        if (w == W && h == H && target) return true;
        target.Reset(); layA.Reset(); layB.Reset(); readback.Reset();
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, bp, &target)) || FAILED(dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, bp, &layA)) || FAILED(dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, bp, &layB))) { err = "描画用の画像の作成(CreateBitmap)に失敗しました"; return false; }
        D2D1_BITMAP_PROPERTIES1 rp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, rp, &readback))) { err = "読み出し用の画像の作成(CreateBitmap)に失敗しました"; return false; }
        W = w; H = h; return true;
    }
    IDWriteTextFormat* fmt(const std::wstring& fam, int weight, float size, bool italic = false) {
        int sz = (int)std::round(size * 8);
        auto key = std::make_tuple(fam, weight, sz, italic);
        auto it = fmts.find(key); if (it != fmts.end()) return it->second.Get();
        if (fmts.size() > 300) fmts.clear();
        ComPtr<IDWriteTextFormat> f;
        dw->CreateTextFormat(fam.empty() ? L"Yu Gothic UI" : fam.c_str(), nullptr, (DWRITE_FONT_WEIGHT)std::max(1, std::min(999, weight)), italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, std::max(1.0f, sz / 8.0f), L"ja-jp", &f);
        if (f) { f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); }
        fmts[key] = f; return f.Get();
    }
};
static Dev g_device;
static std::mutex g_renderMutex;
static Prepared g_prepared;
// 描画のデバイスと準備したデータを捨てる(プラグインの終了時)
void ReleaseRenderer() { std::lock_guard<std::mutex> lk(g_renderMutex); g_device.reset(); g_prepared = Prepared(); }

// ================================================================== 描画の道具
struct Ctx {
    ID2D1DeviceContext* dc; ID2D1SolidColorBrush* br; Dev* d;
    int64_t outC = -1; // 文字の縁取りの色 0xRRGGBB(-1 = 自動)
    D2D1_COLOR_F col(RGB c, double a = 1) const { return D2D1::ColorF((float)(c.r / 255), (float)(c.g / 255), (float)(c.b / 255), (float)Clamp(a, 0, 1)); }
    ID2D1Brush* b(RGB c, double a = 1) { br->SetColor(col(c, a)); br->SetOpacity(1); return br; }
    D2D1_ROUNDED_RECT rr(double x, double y, double w, double h, double r) {
        if (w < 0.5) w = 0.5; r = std::max(0.0, std::min({ r, w / 2, h / 2 }));
        return D2D1::RoundedRect(D2D1::RectF((float)x, (float)y, (float)(x + w), (float)(y + h)), (float)r, (float)r);
    }
    void fillRR(double x, double y, double w, double h, double r, RGB c, double a) { dc->FillRoundedRectangle(rr(x, y, w, h, r), b(c, a)); }
    void strokeRR(double x, double y, double w, double h, double r, RGB c, double a, double lw) { dc->DrawRoundedRectangle(rr(x, y, w, h, r), b(c, a), (float)lw); }
    void fillRect(double x, double y, double w, double h, RGB c, double a) { dc->FillRectangle(D2D1::RectF((float)x, (float)y, (float)(x + w), (float)(y + h)), b(c, a)); }
    void line(double x0, double y0, double x1, double y1, RGB c, double a, double lw) { dc->DrawLine(D2D1::Point2F((float)x0, (float)y0), D2D1::Point2F((float)x1, (float)y1), b(c, a), (float)lw); }
    void circle(double x, double y, double r, RGB c, double a) { dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F((float)x, (float)y), (float)r, (float)r), b(c, a)); }
    // 文字
    double track = 0; // 字間(1文字ごとに後ろに足す px)
    ComPtr<IDWriteTextLayout> layout(IDWriteTextFormat* f, const std::wstring& s) {
        ComPtr<IDWriteTextLayout> L; d->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 100000, 10000, &L);
        if (L && track != 0) { ComPtr<IDWriteTextLayout1> L1; if (SUCCEEDED(L.As(&L1))) L1->SetCharacterSpacing(0, (float)track, 0, DWRITE_TEXT_RANGE{ 0, (UINT32)s.size() }); }
        return L;
    }
    float textW(IDWriteTextFormat* f, const std::wstring& s) {
        if (!f || s.empty()) return 0;
        ComPtr<IDWriteTextLayout> L = layout(f, s); if (!L) return 0;
        DWRITE_TEXT_METRICS m{}; L->GetMetrics(&m); return m.widthIncludingTrailingWhitespace;
    }
    // 文字の縦の中心が y になるように描く(canvas の textBaseline = middle と同じ)
    void text(IDWriteTextFormat* f, const std::wstring& s, double x, double y, RGB fill, double a, double out, bool shadow, double sc, float size) {
        if (!f || s.empty() || a <= 0.001) return;
        ComPtr<IDWriteTextLayout> L = layout(f, s); if (!L) return;
        DWRITE_LINE_METRICS lm{}; UINT32 cnt = 0; L->GetLineMetrics(&lm, 1, &cnt);
        float top = (float)(y + size * 0.36 - lm.baseline);
        auto draw = [&](double dx, double dy, RGB c, double al) { dc->DrawTextLayout(D2D1::Point2F((float)(x + dx), top + (float)dy), L.Get(), b(c, al), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT); };
        if (shadow) draw(0, 1.5 * sc, RGB{ 0, 0, 0 }, a * 0.6);
        if (out > 0) {
            double ow = out * sc; RGB oc = Luminance(fill) > 0.55 ? RGB{ 10, 10, 22 } : RGB{ 255, 255, 255 }; double oa = Luminance(fill) > 0.55 ? 0.9 : 0.92;
            if (outC >= 0) { oc = RGB{ (double)((outC >> 16) & 255), (double)((outC >> 8) & 255), (double)(outC & 255) }; oa = 1; }
            int nd = ow > 2 ? 16 : 8;
            for (int k = 0; k < nd; k++) { double ang = kPi2 * k / nd; draw(cos(ang) * ow, sin(ang) * ow, oc, a * oa); }
        }
        draw(0, 0, fill, a);
    }
    std::wstring fit(IDWriteTextFormat* f, const std::wstring& t, double maxW) {
        if (textW(f, t) <= maxW) return t;
        int n = (int)t.size();
        while (n > 1) { n--; std::wstring s = t.substr(0, n) + L"…"; if (textW(f, s) <= maxW) return s; }
        return L"";
    }
};

static uint32_t Hash32(uint32_t x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16; return x; }
// a, b, c から決まる 0〜1 の乱数(同じ値なら毎回同じ結果)
static double Random01(uint32_t a, uint32_t b, uint32_t c) { return (Hash32(a * 0x9E3779B1u ^ Hash32(b + 0x85EBCA77u * c)) & 0xFFFFFF) / double(0x1000000); }

struct TrCol { RGB base, lift, peak, hiRgb, edge, txt, txtLit; };
// トラックの色から、ノートの塗り・枠・文字などの色を作る
static TrCol ColorsFor(RGB c, const Theme& P) {
    TrCol r; r.base = c; r.lift = MixColor(c, P.hi, 0.42); r.peak = MixColor(c, P.hi, 0.8); r.hiRgb = MixColor(c, P.hi, 0.55); r.edge = MixColor(c, RGB{ 0, 0, 0 }, 0.42);
    r.txt = Luminance(c) > 0.6 ? HexColor("#10132a") : HexColor("#ffffff"); r.txtLit = Luminance(r.lift) > 0.6 ? HexColor("#10132a") : HexColor("#ffffff");
    return r;
}

// ノートに追従: どのフレームから描いても同じになるように、毎回同じ計算で動きを決める
//   - 余白: これから歌うノートが画面の内側に収まっている間は動かない
//   - はみ出したら、少し先のノートに合わせて必要な分だけ動く(中央に戻さない)
//   - 動きは臨界減衰のばねなので、なめらかに加速・減速する(急に動き出さない)
//   - 曲の時間の 1/60 秒刻みで計算するので、隣り合うフレームがぴったり合う
static double CameraAt(const Prepared& pr, const Opts& o, double T) {
    const double n = o.followRows;
    const double h = std::max(0.5, n / 2 - n * Clamp(o.followMargin, 0, 45) / 100); // 余白の高さの半分
    const double look = std::max(0.0, o.followAhead), w = 4.0 / std::max(0.05, o.followSmooth);
    const double step = 1.0 / 60;
    // t 〜 t + look 秒に歌うノートの音域
    auto range = [&](double t, double& mn, double& mx) {
        mn = 1e9; mx = -1e9;
        for (auto& tr : pr.tracks) {
            if (!tr.on) continue;
            auto it = std::lower_bound(tr.notes.begin(), tr.notes.end(), t - 4, [](const Note& a, double v) { return a.t0 < v; });
            for (; it != tr.notes.end() && it->t0 <= t + look; ++it) {
                if (it->rest || it->t1 < t - 0.05) continue;
                mn = std::min(mn, it->pitch); mx = std::max(mx, it->pitch);
            }
        }
        return mn <= mx;
    };
    auto goalOf = [&](double t, double c) {
        double mn, mx;
        if (!range(t, mn, mx)) return c;              // 歌うノートが無い: 動かない
        if (mx - mn > 2 * h) return (mn + mx) / 2;   // 余白より広い: 中央に合わせる
        if (mx > c + h) return mx - h;               // 必要な分だけ動く
        if (mn < c - h) return mn + h;
        return c;                                    // 余白の内側: 動かない
    };
    // 余白があると位置がそれまでの動き全部で決まるので、曲の頭から1回だけ計算して
    // 覚えておく。どのフレームもそれを読む(描く順番が違っても同じ結果になる)
    struct Path { const Prepared* pr = nullptr; uint64_t serial = 0; std::vector<int> sel; double n = 0, m = 0, look = 0, sm = 0; std::vector<double> c, v; };
    static Path P;
    if (P.pr != &pr || P.serial != pr.serial || P.sel != pr.sel || P.n != n || P.m != o.followMargin || P.look != look || P.sm != o.followSmooth) {
        P.pr = &pr; P.serial = pr.serial; P.sel = pr.sel; P.n = n; P.m = o.followMargin; P.look = look; P.sm = o.followSmooth;
        double end = 0; for (auto& tr : pr.tracks) if (tr.on && !tr.notes.empty()) end = std::max(end, tr.notes.back().t1);
        size_t N = (size_t)ceil((end + 5) / step) + 1;
        P.c.assign(N, 0); P.v.assign(N, 0);
        double c, v = 0, mn, mx;
        c = range(0, mn, mx) ? (mn + mx) / 2 : (pr.lo + pr.hi) / 2.0;
        // 最初のノートの位置から始める(曲の頭で長く動かないように)
        for (size_t k = 0; k < N; k++) {
            P.c[k] = c; P.v[k] = v;
            double g = goalOf(k * step, c);
            double a = w * w * (g - c) - 2 * w * v;
            v += a * step; c += v * step;
        }
    }
    if (T <= 0 || P.c.empty()) return P.c.empty() ? (pr.lo + pr.hi) / 2.0 : P.c[0];
    double f = T / step; size_t k = (size_t)floor(f);
    if (k + 1 >= P.c.size()) return P.c.back();
    return P.c[k] + (P.c[k + 1] - P.c[k]) * (f - k);
}

// 歌詞アニメーション: T 秒にノートの歌詞が上がる量(720p での px)
static double EaseCurve(const std::vector<float>& c, double u) {
    u = Clamp(u, 0, 1);
    if (c.size() < 2) return 1 - pow(1 - u, 3); // 標準の動き: ease out cubic
    double f = u * (c.size() - 1); size_t i = (size_t)floor(f); if (i >= c.size() - 1) return c.back();
    return c[i] + (c[i + 1] - c[i]) * (f - i);
}
// 歌詞アニメーション: T 秒にノートの歌詞が上がる量(720p での px)
static double LyricLift(const Opts& o, double t0, double t1, double T) {
    if (T < t0) return 0;
    auto heldAt = [&](double t) { // 上昇して、歌っている間はふよふよ浮かぶ
        double up = o.laHeight * EaseCurve(o.laCurveUp, (t - t0) / o.laUp);
        double ft = t - t0 - o.laUp;
        if (ft > 0) {
            double ramp = std::min(1.0, ft / std::max(0.05, o.laFloatPeriod * 0.25)); // ふよふよは上に着いてから少しずつ始める
            up += o.laFloatAmp * sin(kPi2 * ft / o.laFloatPeriod) * ramp;
        }
        return up;
    };
    if (T <= t1) return heldAt(T);
    double d = (T - t1) / o.laDown; if (d >= 1) return 0;
    return heldAt(t1) * (1 - EaseCurve(o.laCurveDown, d));
}
// 0〜1: 歌詞がどれだけ上がった状態か(上昇の軌道 → 戻りの軌道)。拡大率に使う
static double LyricUpAmount(const Opts& o, double t0, double t1, double T) {
    if (T < t0) return 0;
    auto at = [&](double t) { return EaseCurve(o.laCurveUp, (t - t0) / o.laUp); };
    if (T <= t1) return at(T);
    double d = (T - t1) / o.laDown; if (d >= 1) return 0;
    return at(t1) * (1 - EaseCurve(o.laCurveDown, d));
}

// ================================================================== 1フレームの描画
static bool DrawFrame(const Project& p, const Opts& o0, double T, int W, int H) {
    Opts o = o0;
    const Theme& P = themeFor(p, o);
    // グロー用の描き直し: 選んだ要素だけを透明な画像に描く(1 = 再生バー、2 = パーティクル、4/16 = ピッチ線、8 = 再生箇所、32 = ノート)
    const int only = o.onlyMask;
    const bool headCut = o.head && o.headMask;
    if (only) {
        o.bgMode = 1; o.rows = false; o.grid = false; o.barLines = false; o.beatDiv = 0; o.lyrShow = false; o.flash = false; o.glow = 0;
        if (!(only & 64)) o.lyrics = false; // 64 = ノートの歌詞
        if (!(only & 2)) o.sparks = false;
        // 4 = ピッチ線(再生中)、16 = ピッチ線(再生前・再生後)
        if (!(only & 4)) o.showCur = false;
        if (!(only & 16)) o.showPast = false; // 16 = ピッチ線(再生後)
        if (!(only & 128)) o.showPre = false; // 128 = ピッチ線(再生前)
        if (!(only & (4 | 16 | 128))) o.pitch = false;
        if (!(only & 8)) o.head = false;
    }
    if (o.presetFx) {
        auto& f = P.fx;
        if (f.sparks) o.sparks = *f.sparks; if (f.round) o.round = *f.round; if (f.noteH) o.noteH = *f.noteH;
        if (f.outline) o.outline = *f.outline; if (f.pitchMode) o.pitchMode = *f.pitchMode; if (f.pitchW) o.pitchW = *f.pitchW; if (f.dim) o.dim = *f.dim;
    }
    Prepare(g_prepared, p, o);
    Prepared& pr = g_prepared;
    auto dc = g_device.dc.Get();
    Ctx C{ dc, g_device.brush.Get(), &g_device };
    const bool light = Luminance(P.bg1) > 0.55;
    const RGB actC = P.act;
    const double sc = std::min(W, H) / 720.0;
    const double keysW = o.keys ? std::round(W * (W < H ? 0.09 : 0.055)) : 0;
    double playX = keysW + (W - keysW) * o.playPos / 100, pps = (W - keysW) / o.window;
    double lo = pr.lo, hi = pr.hi;
    {
        // 表示音域: 100% = 曲全体、1% = 1音
        const double full = pr.hi - pr.lo + 1, mid = (pr.lo + pr.hi) / 2.0;
        const double pct = Clamp(o.rangePct, 1, 100);
        double n = pct >= 100 ? full : std::max(1.0, 1 + (full - 1) * (pct - 1) / 99);
        // 追従しない時: 上下位置で動かす(0 = 中央、-100 / 100 = 曲の一番下 / 一番上)
        const double manual = mid + Clamp(o.scrollPct, -100, 100) / 100 * std::max(0.0, (full - n) / 2);
        if (o.pageMode) {
            // 折り返す: ノートは止まったまま再生バーが左から右へ進み、右端で次のページにする
            const TempoMap& tm0 = p.tm;
            bool bars = o.pageBars > 0 && tm0.valid();
            double pt = bars ? o.pageBars * 4.0 * tm0.res : o.window;
            auto pageL = [&](double k) { return bars ? tm0.t2s(k * pt) : k * pt; };
            double k = std::max(0.0, floor((bars ? tm0.s2t(std::max(0.0, T)) : T) / pt));
            double a0 = pageL(k), a1 = pageL(k + 1);
            if (!(a1 > a0)) a1 = a0 + o.window;
            // 追従する時のページの中心: そのページのノートの真ん中
            auto center = [&](double s0, double s1) {
                double mn = 1e9, mx = -1e9;
                for (auto& tr : pr.tracks) { if (!tr.on) continue; for (auto& nn : tr.notes) { if (nn.t1 < s0) continue; if (nn.t0 > s1) break; mn = std::min(mn, nn.pitch); mx = std::max(mx, nn.pitch); } }
                return mn <= mx ? (mn + mx) / 2 : (pr.lo + pr.hi) / 2.0;
            };
            double effL = a0, len = a1 - a0, c = o.follow ? center(a0, a1) : manual;
            if (o.pageSlide > 0 && T - a0 < o.pageSlide && k > 0) {
                double b0 = pageL(k - 1), u = (T - a0) / o.pageSlide; u = 1 - pow(1 - u, 3);
                effL = b0 + (a0 - b0) * u; len = (a0 - b0) + (len - (a0 - b0)) * u;
                if (o.follow) c = center(b0, a0) + (c - center(b0, a0)) * u;
            }
            pps = (W - keysW) / len; playX = keysW + (T - effL) * pps;
            hi = c + n / 2 - 0.5; lo = hi - n + 1;
        } else {
            o.followRows = n;
            // 追従の強さは表示音域に合わせる(設定は無し)
            o.followSens = Clamp(n * 0.15, 0.5, 6);
            double c = o.follow ? CameraAt(pr, o, T) : manual;
            hi = c + n / 2 - 0.5; lo = hi - n + 1;
        }
        if (o.follow) {
            // 歌っている所が画面から出ないようにする(今の音がはみ出したら画面を動かす)
            for (auto& tr : pr.tracks) {
                if (!tr.on) continue;
                double lv, pv;
                if (LineAt(tr.line, T, lv)) pv = lv;
                else { bool f = false; for (auto& nn : tr.notes) if (T >= nn.t0 && T < nn.t1 && !nn.rest) { pv = nn.pitch; f = true; break; } if (!f) continue; }
                double m = std::min(0.5, (hi - lo) / 2);
                if (pv > hi - m) { double d = pv - (hi - m); hi += d; lo += d; }
                if (pv < lo + m) { double d = (lo + m) - pv; hi -= d; lo -= d; }
            }
        }
    }
    const double span = hi - lo + 1, rowH = H / span;
    auto yOf = [&](double pch) { return (hi - pch + 0.5) * rowH; };
    const int loI = (int)floor(lo) - 1, hiI = (int)ceil(hi) + 1;
    const double tL = T - (playX - keysW) / pps, tR = T + (W - playX) / pps;
    const RGB gr = P.grid;
    const double gl = o.glow * sc;
    const TempoMap& tm = p.tm;

    dc->SetTarget(g_device.target.Get());
    dc->BeginDraw();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    // 背景
    if (o.bgMode == 1) dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    else if (o.bgMode == 2) dc->Clear(D2D1::ColorF(0, 1, 0, 1));
    else {
        D2D1_GRADIENT_STOP st[2] = { { 0, C.col(P.bg1) }, { 1, C.col(P.bg2) } };
        ComPtr<ID2D1GradientStopCollection> sc2; dc->CreateGradientStopCollection(st, 2, &sc2);
        ComPtr<ID2D1LinearGradientBrush> lg; dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, (float)H)), sc2.Get(), &lg);
        dc->Clear(C.col(P.bg1)); dc->FillRectangle(D2D1::RectF(0, 0, (float)W, (float)H), lg.Get());
    }
    double bph = 0, pulse = 0;
    if (o.pulse && tm.valid()) { double b = tm.s2t(T) / tm.res; bph = fmod(fmod(b, 1) + 1, 1); pulse = exp(-bph * 6); }

    dc->PushAxisAlignedClip(D2D1::RectF((float)keysW, 0, (float)W, (float)H), D2D1_ANTIALIAS_MODE_ALIASED);
    static const int BLACK[12] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
    auto pc12 = [](int p) { return ((p % 12) + 12) % 12; };
    if (o.rows && o.bgMode == 0) {
        bool tint = o.rowTint && P.hasRows;
        for (int pp = loI; pp <= hiI; pp++) {
            int pc = pc12(pp - o.rowKey); RGB c; double a;
            if (tint) { c = P.rows[pc]; a = P.rowTintA; } else if (BLACK[pc]) { c = P.rowB; a = P.rowBA; } else { c = P.rowW; a = P.rowWA; }
            if (a > 0) C.fillRect(keysW, (hi - pp) * rowH, W - keysW, rowH + 0.6, c, a);
        }
    }
    // グリッド: 小節グリッドと小節内の線は別々に切り替える
    //   beatDiv: 0 = 無し、-1 = 自動、n = n分音符ごと(4 = 4分、8 = 8分、12 = 8分3連 …)
    if (o.barLines || o.beatDiv != 0) {
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        double lw = std::max(1.0, sc);
        if (rowH > 7 * sc) for (int pp = loI; pp <= hiI; pp++) { double y = std::round((hi - pp + 1) * rowH) + 0.5; C.line(keysW, y, W, y, gr, 0.1, lw); }
        for (int pp = loI; pp <= hiI; pp++) if (pc12(pp) == 0) { double y = std::round((hi - pp + 1) * rowH) + 0.5; C.line(keysW, y, W, y, gr, 0.3, lw); }
        if (tm.valid()) {
            const double bar = 4.0 * tm.res; // 4/4
            double kn = floor(tm.s2t(T) / tm.res), beatPx = (tm.t2s((kn + 1) * tm.res) - tm.t2s(kn * tm.res)) * pps;
            int div = o.beatDiv < 0 ? (beatPx >= 150 * sc ? 16 : beatPx >= 70 * sc ? 8 : 4) : o.beatDiv;
            double unit = div > 0 ? bar / div : bar;  // 線の間隔(tick)
            long long k0 = (long long)std::max(0.0, floor(tm.s2t(tL) / unit)), k1 = (long long)ceil(tm.s2t(tR) / unit);
            if (k1 - k0 < 4000) for (long long k = k0; k <= k1; k++) {
                double tick = k * unit;
                bool isBar = std::fmod(tick + 0.5, bar) < 1.0, isBeat = std::fmod(tick + 0.5, (double)tm.res) < 1.0;
                if (isBar ? !o.barLines : div <= 0) continue;
                bool on = isBeat && floor(tick / tm.res + 0.5) == kn;
                double x = std::round(playX + (tm.t2s(tick) - T) * pps) + 0.5;
                C.line(x, 0, x, H, gr, (isBar ? 0.3 : isBeat ? 0.14 : 0.07) + (on ? pulse * 0.3 : 0), isBar ? std::max(1.5, 1.5 * sc) : std::max(1.0, sc));
            }
        }
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }

    // ---- ノート
    struct NJ { double x0, y, w, a0, a1, alpha; bool on, past, lit, rest; const Note* n; TrCol col; double ta; RGB gcol; int ti; };
    struct Act { const Note* n; const PTrack* t; TrCol col; double ta, y; };
    struct LJ { const PTrack* t; RGB rgb; bool hasCur; double cur; double ta; double curEnd; RGB trk; };
    std::vector<NJ> nj; std::vector<Act> act; std::vector<LJ> lj;
    const double nh = rowH * o.noteH / 100, rad = nh * o.round / 100;
    const bool utauNote = P.noteStyle == 1;
    const double uLine = std::max(2.0, rowH * 0.16); // UTAU風: 下側の線の太さ
    // ノートの形を塗る(UTAU風は下側の線だけ)。y はノートの上端(nh の高さで中央合わせ)
    auto fillNote = [&](double x, double y, double w, RGB c, double a) {
        if (!utauNote) { C.fillRR(x, y, w, nh, rad, c, a); return; }
        double bottom = y + nh / 2 + rowH / 2;
        C.fillRR(x, bottom - uLine, w, uLine, 0, c, a);
    };
    // UTAU風: 細い枠(UTAU のエンベロープの見た目)。.ust のエンベロープか、左右を斜めにした台形
    const bool useUstEnv = utauNote && o.envFromUst && p.fmt == "UST";
    auto utauFrame = [&](const Note* n, double x, double y, double w, RGB c, double a) {
        double top = y + nh / 2 - rowH / 2, bottom = y + nh / 2 + rowH / 2 - uLine, h = bottom - top, lw = std::max(1.0, sc);
        if (useUstEnv && n && n->env.size() >= 2) {
            // 音量 100% が行の上端、0% が下端
            for (size_t i = 1; i < n->env.size(); i++) {
                auto& e0 = n->env[i - 1]; auto& e1 = n->env[i];
                C.line(playX + (e0.first - T) * pps, bottom - h * e0.second / 100, playX + (e1.first - T) * pps, bottom - h * e1.second / 100, c, a, lw);
            }
            return;
        }
        // 台形: 下の点を基準に、開始は右へ、終了は左へ傾ける(0 度 = 垂直)
        double xl = x + o.envStartMs / 1000 * pps, xr = x + w + o.envEndMs / 1000 * pps;
        double tl = xl + h * std::tan(Clamp(o.envStartDeg, 0, 89) * kPi2 / 360), tr = xr - h * std::tan(Clamp(o.envEndDeg, 0, 89) * kPi2 / 360);
        if (xr <= xl) return;
        double yTop = top;
        if (tl > tr) {
            // 短いノート: 斜めの線が交わる所で三角形にする
            double ks = (tl - xl) / h, ke = (xr - tr) / h, hh = (xr - xl) / (ks + ke);
            tl = tr = xl + ks * hh; yTop = bottom - hh;
        }
        C.line(xl, bottom, tl, yTop, c, a, lw);
        if (tr > tl) C.line(tl, yTop, tr, yTop, c, a, lw);
        C.line(tr, yTop, xr, bottom, c, a, lw);
    };
    auto& Palette = P.palette;
    // トラックの色: (PFのトラック色を優先 の時)PF の色 > テーマ設定の色 > テーマの色
    auto trackRGB = [&](int ti) -> RGB {
        if (ti < (int)o.trackColors.size() && o.trackColors[ti] >= 0) return FromColorCode((uint32_t)o.trackColors[ti]);
        bool fileC = ti < (int)p.tracks.size() && p.tracks[ti].color >= 0;
        if (fileC && (!o.custom || o.pfColorFirst)) return FromColorCode((uint32_t)p.tracks[ti].color); // PF の色を優先
        if (o.custom && ti < 6 && o.cPalSet[ti]) return Palette[ti];
        if (fileC) return FromColorCode((uint32_t)p.tracks[ti].color);
        return Palette[ti % Palette.size()];
    };
    // 再生バーの周りの「再生中」の範囲: [zxa, zxb] は px、[zta, ztb] は曲の時間
    // ノートとピッチ線は、それぞれ「ノート全体が同じ状態」か「範囲の端で分ける」かを選ぶ
    const bool split = o.noteSplit, lineSplit = o.lineSplit;
    // ノートとピッチ線はそれぞれ範囲の幅を持つ(px、再生バーが中心)。分ける時だけ使う
    const double headR = std::max(1.0, o.headSize * sc), headLW = o.headLine * sc;
    const double zr = split ? std::max(0.0, o.zoneNote) / 2 : 0, zrL = lineSplit ? std::max(0.0, o.zoneLine) / 2 : 0;
    const double zxa = playX - zr, zxb = playX + zr, zta = T - zr / pps, ztb = T + zr / pps;
    const double ztaL = T - zrL / pps, ztbL = T + zrL / pps;
    const RGB BLK{ 0, 0, 0 };
    // 暗くする(濃さではなく明るさ): どの状態か(0 = しない / 1 = 再生後 / 2 = 再生前)とその量。要素ごと
    // 状態ごとの明るさ: -100 = 黒 … 0 = そのまま … 100 = 白
    auto bright = [&](RGB c, double amt) { amt = Clamp(amt / 100, -1, 1); return amt < 0 ? MixColor(c, BLK, -amt) : amt > 0 ? MixColor(c, RGB{ 255, 255, 255 }, amt) : c; };
    // テーマ設定の発音前・発音中・発音後(0 / 1 / 2)の色: 0 以上 = その色、-1 = トラックの色、-2 = 初期値。
    // その後で状態ごとの明るさをかける
    auto noteC = [&](const TrCol& tc, bool lit, int st) {
        int64_t v = o.noteCol[st];
        RGB c = (lit && o.litCol >= 0) ? FromColorCode((uint32_t)o.litCol) : v >= 0 ? FromColorCode((uint32_t)v) : (lit ? tc.lift : tc.base); // 発音中を強調 の間はそちらを優先
        return bright(c, o.noteBri[st]);
    };
    auto lineC = [&](RGB themeC, RGB trackC, int st) {
        int64_t v = o.lineCol[st];
        RGB c = v >= 0 ? FromColorCode((uint32_t)v) : v == -1 ? trackC : themeC;
        return bright(c, o.lineBri[st]);
    };
    // アニメーション効果のトラック指定(1つのトラックだけ描き直す)
    auto trackOut = [&](int ti) { return only && o.onlyTrack >= 0 && ti != o.onlyTrack; };
    for (auto& t : pr.tracks) {
        if (!t.on || trackOut(t.index)) continue;
        RGB tc = trackRGB(t.index);
        TrCol col = ColorsFor(tc, P); double ta = 1;
        RGB gcol = o.glowColor == 1 ? P.hi : o.glowColor == 2 ? RGB{ 255, 255, 255 } : col.base;
        bool hasCur = false; double curT = 0, curE = 0;
        RGB lineRgb = P.hasPitch ? P.pitch : col.hiRgb; // ピッチ線の色の初期値(テーマの色)
        for (auto& n : t.notes) {
            double a0 = n.t0, a1 = n.t1;
            if (a1 < tL - 0.1 || a0 > tR) continue;
            double x0 = playX + (a0 - T) * pps, x1 = playX + (a1 - T) * pps, w = x1 - x0, y = yOf(n.pitch) - nh / 2;
            if (T >= a0 && T < a1) act.push_back({ &n, &t, col, ta, 0 });
            // ノート全体が同じ状態の時: 範囲にかかっている間はノート全体が「再生中」
            bool on = a0 <= ztb && a1 > zta, past = !on && a1 <= zta, lit = on && o.highlight;
            bool onL = a0 <= ztbL && a1 > ztaL; // ピッチ線は自分の範囲を使う
            if (onL && !lineSplit) { if (!hasCur || n.t0 < curT) curT = n.t0; curE = hasCur ? std::max(curE, n.t1) : n.t1; hasCur = true; }
            double alpha = (on || past ? 1 : 0.95) * (n.rest ? 0.45 : 1) * ta;
            nj.push_back({ x0, y, w, a0, a1, alpha, on, past, lit, n.rest, &n, col, ta, gcol, t.index });
        }
        if (o.pitch) lj.push_back({ &t, lineRgb, hasCur, curT, ta, curE, col.base });
    }
    // 光のレイヤー: A = 通常(ぼかし 0.75)、B = 強調(ぼかし 2.2)。canvas の shadowBlur b はガウスぼかしの σ = b/2 くらい
    auto glowPass = [&](ID2D1Bitmap1* lay, double sigma, auto&& drawFn) {
        if (sigma <= 0.05 || !g_device.blur) return;
        dc->PopAxisAlignedClip();
        dc->SetTarget(lay); dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        dc->PushAxisAlignedClip(D2D1::RectF((float)keysW, 0, (float)W, (float)H), D2D1_ANTIALIAS_MODE_ALIASED);
        drawFn();
        dc->PopAxisAlignedClip();
        dc->SetTarget(g_device.target.Get());
        dc->PushAxisAlignedClip(D2D1::RectF((float)keysW, 0, (float)W, (float)H), D2D1_ANTIALIAS_MODE_ALIASED);
        g_device.blur->SetInput(0, lay);
        g_device.blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, (float)sigma);
        dc->DrawImage(g_device.blur.Get());
    };
    if (gl > 0) {
        glowPass(g_device.layA.Get(), gl * 0.75 / 2, [&] { for (auto& j : nj) if (!j.lit) fillNote(j.x0, j.y, j.w, j.gcol, j.alpha * (j.past ? 0.45 : 1)); });
        bool anyLit = false; for (auto& j : nj) if (j.lit) anyLit = true;
        if (anyLit) glowPass(g_device.layB.Get(), gl * 2.2 / 2, [&] { for (auto& j : nj) if (j.lit) fillNote(j.x0, j.y, j.w, j.gcol, j.alpha); });
    }
    // 範囲の端で分ける時: ノートを最大3つに分けて、それぞれの範囲で切って描く(0 = 再生前、1 = 再生中、2 = 再生後)
    auto zoneClip = [&](int st, auto&& fn) {
        if (!split) { fn(); return; }
        double l = st == 2 ? -1e6 : st == 1 ? zxa : zxb, r = st == 2 ? zxa : st == 1 ? zxb : 1e6;
        l = std::max(l, keysW); r = std::min(r, (double)W); if (r <= l) return;
        dc->PushAxisAlignedClip(D2D1::RectF((float)l, 0, (float)r, (float)H), D2D1_ANTIALIAS_MODE_ALIASED);
        fn();
        dc->PopAxisAlignedClip();
    };
    auto pieces = [&](const NJ& j, auto&& fn) {
        if (!split) { fn(j.on ? 1 : j.past ? 2 : 0); return; }
        double x1 = j.x0 + j.w;
        if (j.x0 < zxa) zoneClip(2, [&] { fn(2); });
        if (x1 > zxa && j.x0 < zxb) zoneClip(1, [&] { fn(1); });
        if (x1 > zxb) zoneClip(0, [&] { fn(0); });
    };
    for (auto& j : nj) {
        if (only && !(only & 32)) break; // 32 = ノート
        pieces(j, [&](int st) {
            if (!(st == 0 ? o.showNotePre : st == 1 ? o.showNoteCur : o.showNotePast)) return; // 表示しない状態
            bool on = st == 1, past = st == 2, lit = on && o.highlight;
            double alpha = (on || past ? 1 : 0.95) * (j.rest ? 0.45 : 1) * j.ta;
            RGB fc = noteC(j.col, lit, st);
            if (utauNote) {
                // UTAU風: 中は透明、強調中だけ薄く塗る
                if (lit) C.fillRR(j.x0, j.y + nh / 2 - rowH / 2, j.w, rowH, 0, fc, alpha * 0.18);
                utauFrame(j.n, j.x0, j.y, j.w, MixColor(fc, HexColor("#ffffff"), 0.25), alpha * 0.9);
                fillNote(j.x0, j.y, j.w, fc, alpha);
            } else {
                C.fillRR(j.x0, j.y, j.w, nh, rad, fc, alpha);
                if (o.outline > 0) C.strokeRR(j.x0, j.y, j.w, nh, rad, P.hasEdge ? P.edge : j.col.edge, alpha, o.outline * sc);
            }
            if (on && !split && o.progress && T > j.a0) { double u = Clamp((T - j.a0) / (j.a1 - j.a0), 0, 1); RGB pc = o.progressCol >= 0 ? FromColorCode((uint32_t)o.progressCol) : j.col.peak; if (utauNote) fillNote(j.x0, j.y, j.w * u, pc, alpha); else C.fillRR(j.x0, j.y, j.w * u, nh, rad, pc, alpha); }
            if (lit && !utauNote) C.strokeRR(j.x0, j.y, j.w, nh, rad, actC, j.ta, std::max(1.2, 1.7 * sc));
        });
        if (o.flash && o.showNoteCur) { double d = T - j.a0; if (d >= 0 && d < 0.32) C.fillRR(j.x0, j.y, j.w, nh, rad, P.hi, (1 - d / 0.32) * Clamp(o.flashAmt / 100, 0, 1) * j.ta); }
    }

    // ---- ピッチ線
    auto lineGeom = [&](const Line& ln, double from, double to) -> ComPtr<ID2D1PathGeometry> {
        auto& X = ln.x; auto& Y = ln.y; auto& B = ln.b; size_t n = X.size();
        if (!n || to <= from || to < X[0] || from > X[n - 1]) return nullptr;
        ComPtr<ID2D1PathGeometry> geo; g_device.fac->CreatePathGeometry(&geo); ComPtr<ID2D1GeometrySink> sk; geo->Open(&sk);
        auto px = [&](double tt) { return (float)(playX + (tt - T) * pps); };
        size_t i = std::lower_bound(X.begin(), X.end(), from) - X.begin(); bool on = false; int pts = 0;
        auto begin = [&](float x, float y) { if (on) sk->EndFigure(D2D1_FIGURE_END_OPEN); sk->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_HOLLOW); on = true; pts = 1; };
        if (i > 0 && i < n && !B[i] && X[i] > from) { double d = X[i] - X[i - 1]; if (d == 0) d = 1e-9; double f = (from - X[i - 1]) / d; begin(px(from), (float)yOf(Y[i - 1] + (Y[i] - Y[i - 1]) * f)); }
        for (; i < n && X[i] <= to; i++) { float x = px(X[i]), y = (float)yOf(Y[i]); if (!on || B[i]) begin(x, y); else { sk->AddLine(D2D1::Point2F(x, y)); pts++; } }
        if (on && i > 0 && i < n && !B[i] && X[i] > to) { double d = X[i] - X[i - 1]; if (d == 0) d = 1e-9; double f = (to - X[i - 1]) / d; sk->AddLine(D2D1::Point2F(px(to), (float)yOf(Y[i - 1] + (Y[i] - Y[i - 1]) * f))); }
        if (on) sk->EndFigure(D2D1_FIGURE_END_OPEN);
        sk->Close();
        return on ? geo : nullptr;
    };
    const double lw = o.pitchW * sc;
    // 曲の時間 from で濃さ a、to で 0 になるブラシ
    auto fadeBrush = [&](RGB c, double a, double from, double to) -> ComPtr<ID2D1LinearGradientBrush> {
        double xa = playX + (from - T) * pps, xb = playX + (to - T) * pps;
        D2D1_GRADIENT_STOP st[2] = { { 0, C.col(c, a) }, { 1, C.col(c, 0) } };
        ComPtr<ID2D1GradientStopCollection> sc2; dc->CreateGradientStopCollection(st, 2, &sc2);
        ComPtr<ID2D1LinearGradientBrush> lg; dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F((float)xa, 0), D2D1::Point2F((float)xb, 0)), sc2.Get(), &lg);
        return lg;
    };
    // 減衰の強さ s(0〜100%)-> 消えるまでの秒数。0 = 減衰しない、100 = すぐ消える
    auto fadeLen = [](double s, double span) { s = Clamp(s / 100, 0, 1); return s <= 0 ? -1.0 : s >= 1 ? 0.0 : span * (1 - s) / s; };
    auto drawLines = [&](bool) {
        for (auto& L : lj) {
            double v0 = tL - 0.3, v1 = tR + 0.3;
            double cur = lineSplit ? ztaL : L.hasCur ? std::min(L.cur, ztaL) : ztaL, pre = !lineSplit && L.hasCur ? std::max(L.curEnd, ztbL) : std::max(T, ztbL);
            double pa = L.ta; RGB pc = lineC(L.rgb, L.trk, 2), fc = lineC(L.rgb, L.trk, 0), nc = lineC(L.rgb, L.trk, 1);
            auto stroke = [&](double from, double to, ID2D1Brush* br) {
                from = std::max(from, v0); to = std::min(to, v1); if (to <= from) return;
                auto gm = lineGeom(L.t->line, from, to); if (gm) dc->DrawGeometry(gm.Get(), br, (float)lw, g_device.sButt.Get());
            };
            if (o.showPast) {
                double fl = fadeLen(o.pastFade, std::max(0.1, cur - tL));
                if (fl < 0) stroke(v0, cur, C.b(pc, pa));
                else if (fl > 0) { auto br = fadeBrush(pc, pa, cur, cur - fl); stroke(cur - fl, cur, br.Get()); }
            }
            if (o.showCur) stroke(cur, pre, C.b(nc, L.ta));
            if (o.showPre) {
                double fl = fadeLen(o.preFade, std::max(0.1, tR - pre));
                if (fl < 0) stroke(pre, v1, C.b(fc, L.ta));
                else if (fl > 0) { auto br = fadeBrush(fc, L.ta, pre, pre + fl); stroke(pre, pre + fl, br.Get()); }
            }
        }
    };
    if (o.pitch && !lj.empty()) {
        if (gl > 0) glowPass(g_device.layA.Get(), gl * 0.7 / 2, [&] { drawLines(true); });
        drawLines(false);
    }
    for (auto& a : act) { double lv; a.y = yOf(LineAt(a.t->line, T, lv) ? lv : CurveAt(*a.n, T)); }
    // 再生箇所の図形: 0 = 円、3 = 三角形、4 = 四角形、5 = 五角形、6 = 六角形、10 = 星
    auto shapeGeo = [&](double cx, double cy, double r, int shape) -> ComPtr<ID2D1Geometry> {
        if (shape == 0) { ComPtr<ID2D1EllipseGeometry> e; g_device.fac->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F((float)cx, (float)cy), (float)r, (float)r), &e); return e; }
        int n = shape;
        ComPtr<ID2D1PathGeometry> geo; g_device.fac->CreatePathGeometry(&geo); ComPtr<ID2D1GeometrySink> sk; geo->Open(&sk);
        for (int i = 0; i < n; i++) {
            double rr = shape == 10 && (i & 1) ? r * 0.45 : r, a = -kPi2 / 4 + kPi2 * i / n + (n == 4 ? kPi2 / 8 : 0);
            D2D1_POINT_2F pt = D2D1::Point2F((float)(cx + cos(a) * rr), (float)(cy + sin(a) * rr));
            if (i == 0) sk->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED); else sk->AddLine(pt);
        }
        sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->Close();
        return geo;
    };
    // 縦横比つきの再生箇所の図形(AviUtl と同じ: + = 細く、- = 平たく)
    auto headGeo = [&](double cx, double cy, double r, double grow) -> ComPtr<ID2D1Geometry> {
        auto geo = shapeGeo(cx, cy, r + grow, o.headShape);
        double a = Clamp(o.headAspect / 100, -0.99, 0.99);
        if (a == 0) return geo;
        float sx = (float)(1 - std::max(0.0, a)), sy = (float)(1 + std::min(0.0, a));
        ComPtr<ID2D1TransformedGeometry> tg;
        g_device.fac->CreateTransformedGeometry(geo.Get(), D2D1::Matrix3x2F::Scale(sx, sy, D2D1::Point2F((float)cx, (float)cy)), &tg);
        return tg;
    };
    if (o.head && !act.empty()) {
        auto headC = [&](const Act& a) { return o.markerCol >= 0 ? FromColorCode((uint32_t)o.markerCol) : o.markerCol == -1 ? a.col.base : P.hasPitch ? P.pitch : a.col.hiRgb; };
        for (auto& a : act) {
            auto geo = headGeo(playX, a.y, headR, 0);
            if (headLW > 0) dc->DrawGeometry(geo.Get(), C.b(headC(a), a.ta), (float)headLW);
            else dc->FillGeometry(geo.Get(), C.b(headC(a), a.ta));
        }
    }

    // ---- ノートの歌詞
    if (o.lyrics) {
        // 出力の px でのサイズ(o.lyricPx)。0 なら自動のサイズを lyricSize % で拡大縮小
        double fs = o.lyricPx > 0 ? o.lyricPx : std::max(8.0, std::min(nh * 0.62, 24 * sc) * o.lyricSize / 100), fsA = o.lyricPx > 0 ? fs : std::max(8.0, std::min(18 * sc, fs * 0.9));
        // 発音前・発音中・発音後の歌詞の色はテーマ設定から(-1 = 自動)
        // テーマ設定の色が優先。無ければ本体の 文字の色(自動 / 白 / 黒 / 指定した色)
        auto lyricC = [&](int st, RGB autoC) {
            if (o.lyCol[st] >= 0) return FromColorCode((uint32_t)o.lyCol[st]);
            if (o.lyColorMode == 1) return RGB{ 255, 255, 255 };
            if (o.lyColorMode == 2) return RGB{ 0, 0, 0 };
            if (o.lyColorMode == 3) return FromColorCode(o.lyColorC);
            return autoC;
        };
        C.outC = o.lyOutC; // 縁取りの色(-1 = 自動)
        for (auto& j : nj) {
            if (j.n->lyric.empty() && (o.lyricSource == 0 || j.n->phon.empty())) continue;
            if (j.x0 + j.w < -20 || j.x0 > W) continue;
            std::wstring word = FromUtf8(j.n->lyric);
            if (!j.n->phon.empty()) {
                if (o.lyricSource == 1) word = FromUtf8(j.n->phon);
                else if (o.lyricSource == 2) word += L" [" + FromUtf8(j.n->phon) + L"]";
            }
            // 範囲の端で分ける時は文字も範囲で切るので、ずれないように全部同じ太さにする
            int wgtFix = o.lyWeight != 0 ? o.lyWeight : split ? 650 : (j.on ? 700 : 600);
            bool inside = false; std::wstring txtIn, txtAb;
            if (o.lyricMode != 2) {
                auto f = g_device.fmt(o.font, wgtFix, (float)fs);
                double avail = j.w - 8 * sc;
                txtIn = o.lyricMode == 1 ? C.fit(f, word, avail) : (C.textW(f, word) <= avail ? word : L"");
                inside = !txtIn.empty();
            }
            if (!inside && o.lyricMode != 1) txtAb = C.fit(g_device.fmt(o.font, wgtFix, (float)fsA), word, std::max(j.w, 80 * sc));
            NJ jj = j; if (!inside) jj.w = std::max(j.w, 80 * sc); // ノートの上の歌詞は、ノートより広くてもよい
            const bool anim = o.lyrAnim && !j.rest && (o.laTrack < 0 || j.ti == o.laTrack);
            // 1文字ずつに分ける(サロゲートペアや結合文字は前の文字とまとめる)
            auto splitChars = [](const std::wstring& s) {
                std::vector<std::wstring> r;
                for (size_t i = 0; i < s.size();) {
                    size_t n = (IS_HIGH_SURROGATE(s[i]) && i + 1 < s.size()) ? 2 : 1;
                    while (i + n < s.size() && ((s[i + n] >= 0x0300 && s[i + n] <= 0x036F) || s[i + n] == 0x3099 || s[i + n] == 0x309A || s[i + n] == 0xFE0F)) n++;
                    r.push_back(s.substr(i, n)); i += n;
                }
                return r;
            };
            // 歌詞を描く。歌詞アニメーションでは1文字ずつ上昇・ふよふよ・戻りをして、
            // 前の文字より少しずつ遅らせる(ウェーブ)
            auto drawLyric = [&](IDWriteTextFormat* f, const std::wstring& txt, double x, double y, float size, bool onNoteText, RGB onCol, double alpha, int st) {
                if (!anim) { C.text(f, txt, x, y, lyricC(st, onCol), alpha, o.lyOut, o.lyShadow, sc, size); return; }
                auto cs = splitChars(txt);
                bool wave = o.laDelay > 0 && cs.size() > 1;
                size_t n = cs.size();
                std::vector<double> lift(n), zoom(n), adv(n);
                double w0 = 0, wz = 0;
                std::wstring prefix;
                for (size_t k = 0; k < n; k++) {
                    double d = wave ? k * o.laDelay : 0;
                    lift[k] = LyricLift(o, j.a0 + d, j.a1 + d, T) * sc;
                    zoom[k] = o.laZoom != 100 ? 1 + (o.laZoom / 100 - 1) * LyricUpAmount(o, j.a0 + d, j.a1 + d, T) : 1;
                    // この文字の送り幅(前の文字とまとめて測るので、カーニングが残る)
                    double before = prefix.empty() ? 0 : C.textW(f, prefix);
                    prefix += cs[k];
                    adv[k] = C.textW(f, prefix) - before;
                    w0 += adv[k]; wz += adv[k] * zoom[k];
                }
                // 拡大した幅で並べて重ならないようにする。歌詞全体は元の位置の中央のまま
                double cx = x + (w0 - wz) / 2;
                for (size_t k = 0; k < n; k++) {
                    double cw = adv[k] * zoom[k], mid = cx + cw / 2, yy = y - lift[k];
                    // 文字ごとの状態(遅らせた始まりと終わり)で色を決める。混ぜずにぴったり切り替える:
                    // 発音前・発音中・発音後 の色は歌詞アニメーションの設定から。空欄 = 自動
                    double dk = wave ? k * o.laDelay : 0;
                    int stK = T < j.a0 ? 0 : T < j.a1 ? 1 : 2; (void)dk; // アニメーションではなく、ノートを歌っているかで色を決める
                    
                    RGB autoC = (onNoteText && lift[k] > 0) ? P.fg : onCol; // ノートの外: 背景の文字の色
                    RGB col = lyricC(stK, autoC);
                    D2D1::Matrix3x2F prev; dc->GetTransform(&prev);
                    if (zoom[k] != 1) dc->SetTransform(D2D1::Matrix3x2F::Scale((float)zoom[k], (float)zoom[k], D2D1::Point2F((float)mid, (float)yy)) * prev);
                    C.text(f, cs[k], mid - adv[k] / 2, yy, col, alpha, o.lyOut, o.lyShadow, sc, size);
                    if (zoom[k] != 1) dc->SetTransform(prev);
                    cx += cw;
                }
            };
            pieces(jj, [&](int st) {
                if (!(st == 0 ? o.showNotePre : st == 1 ? o.showNoteCur : o.showNotePast)) return; // ノートと一緒に隠す
                bool past = st == 2, lit = st == 1 && o.highlight;
                if (inside) {
                    auto f = g_device.fmt(o.font, wgtFix, (float)fs);
                    drawLyric(f, txtIn, j.x0 + 5 * sc, j.y + nh / 2 + sc * 0.5, (float)fs, true, lit ? j.col.txtLit : j.col.txt, (past ? 0.75 : 1) * (j.rest ? 0.5 : 1) * j.ta, st);
                } else if (!txtAb.empty()) {
                    auto f = g_device.fmt(o.font, wgtFix, (float)fsA);
                    drawLyric(f, txtAb, j.x0 + 2 * sc, j.y - fsA * 0.7, (float)fsA, false, P.fg, (past ? 0.55 : 1) * (j.rest ? 0.5 : 1) * j.ta, st);
                }
            });
        }
        C.outC = -1;
    }

    // ---- パーティクル(出た時刻だけで位置が決まるので、どのフレームでも同じ)。数 0 = 無し
    if (o.sparks && o.pRate >= 1) {
        const double rate = Clamp(o.pRate, 1, 2000), lam = -log(0.985) * 60, gacc = 60 * sc;
        if (!light) dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
        for (auto& t : pr.tracks) {
            if (!t.on || trackOut(t.index)) continue;
            RGB tc = trackRGB(t.index);
            // ピッチ線と同じ選び方: 0 = テーマ / 1 = トラックの色(明るめ) / 2 = トラックの色 / 3 = 白
            TrCol pcol = ColorsFor(tc, P);
            RGB c = o.particleCol >= 0 ? FromColorCode((uint32_t)o.particleCol) : o.particleCol == -1 ? pcol.base : pcol.hiRgb;
            long long kEnd = (long long)floor(T * rate), kStart = (long long)floor((T - 1.0) * rate) + 1;
            size_t ni = 0;
            for (long long k = std::max(0LL, kStart); k <= kEnd; k++) {
                double ts = k / rate;
                const Note* on = nullptr;
                while (ni < t.notes.size() && t.notes[ni].t1 <= ts) ni++;
                for (size_t q = ni > 3 ? ni - 3 : 0; q < t.notes.size() && t.notes[q].t0 <= ts; q++) if (ts >= t.notes[q].t0 && ts < t.notes[q].t1) { on = &t.notes[q]; break; }
                if (!on) continue;
                double life = 0.5 + Random01((uint32_t)k, t.index, 1) * 0.5, age = T - ts; if (age >= life || age < 0) continue;
                double lv, y0 = yOf(LineAt(t.line, ts, lv) ? lv : CurveAt(*on, ts)) + (Random01((uint32_t)k, t.index, 2) - 0.5) * 4 * sc;
                double ang = Random01((uint32_t)k, t.index, 3) * kPi2, sp = (30 + Random01((uint32_t)k, t.index, 4) * 120) * sc;
                double vx = cos(ang) * sp, vy = sin(ang) * sp - 20 * sc, s = (0.5 + Random01((uint32_t)k, t.index, 5)) * o.pSize * sc;
                // 飛び散る(だんだん遅くなる) + 左への流れ + 重力
                double x = playX + vx * (1 - exp(-lam * age)) / lam - o.pFlow * sc * age, y = y0 + vy * age + 0.5 * gacc * age * age;
                double kk = (life - age) / life, rr = s * (0.4 + kk * 0.6), al = kk * (light ? 0.9 : 0.8);
                if (o.pShape == 0) C.circle(x, y, rr, c, al);
                else { auto geo = shapeGeo(x, y, rr, o.pShape); dc->FillGeometry(geo.Get(), C.b(c, al)); }
            }
        }
        dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    }
    // ---- 再生バー
    {
        double plw = std::max(1.5, 2 * sc) * (1 + pulse * 0.9);
        if (gl > 0) glowPass(g_device.layA.Get(), gl * (0.8 + pulse) / 2, [&] { C.line(playX, 0, playX, H, P.play, 0.9, plw); });
        if (!o.showPlayhead || (only && !(only & 1))) {}
        else if (headCut && !act.empty()) {
            // 再生箇所の図形の所は、再生バーをくり抜く
            ComPtr<ID2D1RectangleGeometry> rg; g_device.fac->CreateRectangleGeometry(D2D1::RectF((float)(playX - plw / 2), 0, (float)(playX + plw / 2), (float)H), &rg);
            ComPtr<ID2D1Geometry> cur = rg;
            for (auto& a : act) {
                auto hg = headGeo(playX, a.y, headR, headLW > 0 ? headLW / 2 : 0);
                ComPtr<ID2D1PathGeometry> out; g_device.fac->CreatePathGeometry(&out); ComPtr<ID2D1GeometrySink> sk; out->Open(&sk);
                cur->CombineWithGeometry(hg.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sk.Get()); sk->Close();
                cur = out;
            }
            dc->FillGeometry(cur.Get(), C.b(P.play, 0.9));
        } else C.line(playX, 0, playX, H, P.play, 0.9, plw);
    }
    dc->PopAxisAlignedClip();

    // ---- 鍵盤
    if (keysW > 0 && !only) {
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        C.fillRect(0, 0, keysW, H, P.keyW, 1);
        for (int pp = hiI; pp >= loI; pp--) if (BLACK[pc12(pp)]) C.fillRect(0, (hi - pp) * rowH, keysW * 0.64, rowH, P.keyB, 1);
        for (auto& a : act) { int pp = (int)std::round(a.n->pitch); bool isB = BLACK[pc12(pp)]; C.fillRect(0, (hi - pp) * rowH, isB ? keysW * 0.64 : keysW, rowH, a.col.base, 1); }
        for (int pp = hiI; pp >= loI; pp--) { int m = pc12(pp); if (m == 0 || m == 5) { double y = std::round((hi - pp + 1) * rowH) + 0.5; C.line(0, y, keysW, y, gr, 0.35, std::max(1.0, sc)); } }
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if (rowH > 9 * sc) {
            float fsz = (float)std::min(rowH * 0.7, 13 * sc);
            auto f = g_device.fmt(L"Consolas", 600, fsz);
            RGB kc = Luminance(P.keyW) > 0.55 ? HexColor("#1a1c2a") : HexColor("#f2f2f6");
            for (int pp = loI; pp <= hiI; pp++) if (pc12(pp) == 0) {
                std::wstring s = L"C" + std::to_wstring((int)floor(pp / 12.0) - 1);
                double w = C.textW(f, s);
                C.text(f, s, keysW - 5 * sc - w, (hi - pp + 0.5) * rowH, kc, 1, 0, false, sc, fsz);
            }
        }
        C.fillRect(keysW - 1, 0, 1.5, H, gr, 0.5);
    }

    // ---- 歌詞の枠(配布版では使っていない)
    CurLine cur;
    if (o.lyrShow && !pr.lines.empty() && CurrentLyricLine(pr.lines, T, cur, o.lbStay) && cur.alpha > 0.01) {
        const LyrLine& L = *cur.line;
        double mg = std::max(14 * sc, H * 0.025), fs = 28 * sc * o.lyrSize / 100;
        double maxW = std::max(40 * sc, std::min(W * Clamp(o.lbWidth, 5, 100) / 100, W - keysW - 2 * mg));
        bool shadow = !o.lyrBox;
        std::wstring fam = o.lbFont.empty() ? o.font : o.lbFont;
        auto f = g_device.fmt(fam, o.lbWeight, (float)fs);
        auto f3 = g_device.fmt(fam, 600, (float)(fs * 0.7));
        C.track = o.lbTrack * sc;
        double spW = C.textW(f, L" ");
        RGB sung = o.lbSungC >= 0 ? FromColorCode((uint32_t)o.lbSungC) : P.act, idle = o.lbIdleC >= 0 ? FromColorCode((uint32_t)o.lbIdleC) : P.fg; double ua = o.lbUnsung / 100;
        RGB prevC = o.lbPrevC >= 0 ? FromColorCode((uint32_t)o.lbPrevC) : idle, nextC = o.lbNextC >= 0 ? FromColorCode((uint32_t)o.lbNextC) : idle;
        double prevA = o.lbPrevC >= 0 ? 0.9 : 0.5, nextA = o.lbNextC >= 0 ? 0.9 : 0.5;
        // 字間・行間(720p での px)、文字サイズ: 同じ枠の中で、文字をこの割合(%)の大きさで描く
        const double kT = Clamp(o.lbTextPct, 5, 400) / 100;
        double al = cur.alpha, lh = std::max(fs * 0.3, fs * 130 / 100 + (o.lbLineMode == 1 ? 0 : o.lbLineGap * sc)), padX = 18 * sc, padY = 12 * sc;
        auto place = [&](double bw, double bh, double& x, double& y) {
            // 上 / 下 と 横位置: 0 = 一番左(鍵盤の右)、100 = 一番右
            bool top = o.lyrPos == 3 || o.lyrPos == 4;
            x = keysW + mg + std::max(0.0, W - keysW - 2 * mg - bw) * Clamp(o.lbX, 0, 100) / 100;
            y = top ? mg : H - mg - bh;
        };
        auto panel = [&](double x, double y, double bw, double bh) {
            if (!(o.lyrBox && o.lbPanelA > 0)) return;
            C.fillRR(x, y, bw, bh, 14 * sc, o.lbPanelC >= 0 ? FromColorCode((uint32_t)o.lbPanelC) : P.bg1, o.lbPanelA / 100 * al);
            C.strokeRR(x, y, bw, bh, 14 * sc, P.grid, 0.4 * o.lbPanelA / 100 * al, std::max(1.0, sc));
        };
        auto lineText = [&](const LyrLine* l) { std::wstring s; if (l) for (size_t i = 0; i < l->tokens.size(); i++) { if (i) s += l->join; s += l->tokens[i].text; } return s; };
        // 発音の終わり: 同じ行の次の発音の頭か、行の終わり
        auto tokEnd = [&](const LyrLine& l, size_t ti) { return ti + 1 < l.tokens.size() ? l.tokens[ti + 1].t : (l.t1 ? l.t1 : l.tokens[ti].t + 0.5); };
        // 1つの発音を、カラオケの塗り方で描く(base = 描く時の変換)
        auto drawTok = [&](const std::wstring& txt, double tw, double t0, double te, double px, double cy, const D2D1::Matrix3x2F& base) {
            bool kar = o.lyrKaraoke, on = kar && T >= t0; double prog = Clamp((T - t0) / std::max(0.05, te - t0), 0, 1); bool live = on && T < te;
            if (kar && o.lbKStyle == 1) {
                if (!(on && prog >= 1)) C.text(f, txt, px, cy, idle, al * ua, 0, shadow, sc, (float)fs);
                if (on) {
                    dc->PushAxisAlignedClip(D2D1::RectF((float)(px - 4 * sc), (float)(cy - lh), (float)(px + tw * prog), (float)(cy + lh)), D2D1_ANTIALIAS_MODE_ALIASED);
                    C.text(f, txt, px, cy, sung, al, 0, shadow, sc, (float)fs);
                    dc->PopAxisAlignedClip();
                }
                return;
            }
            double a2 = al * (kar && !on ? ua : 1);
            if (kar && o.lbKStyle == 2 && live) {
                float gsc = (float)(1 + 0.16 * sin(3.14159265 * prog));
                D2D1_POINT_2F c0 = D2D1::Point2F((float)(px + tw / 2), (float)cy);
                dc->SetTransform(D2D1::Matrix3x2F::Scale(gsc, gsc, c0) * base);
                C.text(f, txt, px, cy, sung, a2, 0, shadow, sc, (float)fs);
                dc->SetTransform(base);
            } else C.text(f, txt, px, cy, on ? sung : idle, a2, 0, shadow, sc, (float)fs);
            if (kar && o.lbKStyle == 3 && live) C.fillRect(px, cy + fs * 0.52, tw, std::max(2.0, fs * 0.07), sung, al);
        };
        auto ease = [](double u) { u = Clamp(u, 0, 1); return 1 - pow(1 - u, 3); };

        if (o.lbLineMode == 1) {
            // 発音毎に更新: 発音を1列に並べ、歌っている(か次に歌う)発音を左端に置く。
            // 歌い終わったら、次の発音が左端に来るように列をスライドする
            struct Tk { const std::wstring* t; double t0, te, x, w; };
            std::vector<Tk> tk; double xx = 0;
            for (int li = std::max(0, cur.idx - 1); li < (int)pr.lines.size(); li++) {
                const LyrLine& l = pr.lines[li];
                if (!tk.empty()) xx += spW * 2; // 行と行の間
                for (size_t ti = 0; ti < l.tokens.size(); ti++) {
                    if (ti) xx += (l.join == L" " || l.tokens[ti - 1].gap) ? spW : 0;
                    double tw = C.textW(f, l.tokens[ti].text);
                    tk.push_back({ &l.tokens[ti].text, l.tokens[ti].t, tokEnd(l, ti), xx, tw }); xx += tw;
                }
                if (li > cur.idx && xx > maxW * 3) break;
            }
            if (!tk.empty()) {
                size_t h = tk.size() - 1; for (size_t i = 0; i < tk.size(); i++) if (tk[i].te > T) { h = i; break; }
                double headX = tk[h].x; const double dur = 0.15;
                if (h > 0 && T >= tk[h - 1].te && T < tk[h - 1].te + dur) headX = tk[h - 1].x + (tk[h].x - tk[h - 1].x) * ease((T - tk[h - 1].te) / dur);
                // 1行のノート数 の全角文字が入る幅(最大幅 まで)
                double innerW = std::min(maxW, std::max(fs, std::max(1, o.lbMaxNotes) * (fs + o.lbTrack * sc)));
                double bw = innerW + padX * 2, bh = lh + padY * 2, x, y; place(bw, bh, x, y);
                panel(x, y, bw, bh);
                dc->PushAxisAlignedClip(D2D1::RectF((float)(x + padX * 0.5), (float)y, (float)(x + bw - padX * 0.5), (float)(y + bh)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                double cy = y + padY + lh / 2;
                D2D1::Matrix3x2F base = D2D1::Matrix3x2F::Scale((float)kT, (float)kT, D2D1::Point2F((float)(x + padX), (float)cy));
                dc->SetTransform(base);
                for (auto& k : tk) {
                    double px = x + padX + k.x - headX;
                    if (x + padX + (px + k.w - x - padX) * kT < x || x + padX + (px - x - padX) * kT > x + bw) continue;
                    drawTok(*k.t, k.w, k.t0, k.te, px, cy, base);
                }
                dc->SetTransform(D2D1::Matrix3x2F::Identity());
                dc->PopAxisAlignedClip();
            }
        } else {
            struct It { const LyrTok* tk; std::wstring txt; double tw, gapBefore; };
            struct Row { std::vector<It> items; double w = 0; };
            bool spaced = L.join == L" ";
            std::vector<Row> rows; Row row;
            for (auto& tk : L.tokens) {
                double tw = C.textW(f, tk.text);
                double lead = row.items.empty() ? 0 : (spaced || row.items.back().tk->gap ? spW : 0);
                if (!row.items.empty() && row.w + lead + tw > maxW && rows.size() < 2) { rows.push_back(row); row = Row(); lead = 0; }
                row.w += lead + tw; row.items.push_back({ &tk, tk.text, tw, lead });
            }
            rows.push_back(row);
            double fs2 = fs * 62 / 100, lh2 = fs2 * 1.45, w2 = 0;
            struct Sec { std::wstring t; double tw, sp, at; };
            std::vector<Sec> sec; auto f2 = g_device.fmt(fam, 600, (float)fs2);
            if (o.lyr2 == 1) {
                bool diff = false; std::vector<std::wstring> rt; for (auto& tk : L.tokens) { rt.push_back(ToRomaji(tk.text)); if (rt.back() != tk.text) diff = true; }
                if (diff) {
                    double sp2 = C.textW(f2, L" ");
                    for (size_t i = 0; i < rt.size(); i++) { double tw = C.textW(f2, rt[i]); sec.push_back({ rt[i], tw, (spaced || L.tokens[i].gap) ? sp2 : 0, L.tokens[i].t }); w2 += tw + sec.back().sp; }
                    if (!sec.empty()) w2 -= sec.back().sp;
                }
            }
            std::wstring nextTxt = o.lyrNext ? lineText(cur.next) : L"", prevTxt = o.lyrPrev ? lineText(cur.prev) : L"";
            double nW = nextTxt.empty() ? 0 : std::min((double)C.textW(f3, nextTxt), maxW);
            double pW = prevTxt.empty() ? 0 : std::min((double)C.textW(f3, prevTxt), maxW);
            double wid = std::max({ w2, nW, pW }); for (auto& r : rows) wid = std::max(wid, r.w);
            if (wid <= 0) wid = 1;
            double k = std::min(1.0, maxW / wid);
            double hPrev = prevTxt.empty() ? 0 : lh * 0.8, hCur = rows.size() * lh + (sec.empty() ? 0 : lh2), hNext = nextTxt.empty() ? 0 : lh * 0.8;
            double bw = wid * k + padX * 2, bh = (hPrev + hCur + hNext) * k + padY * 2, x, y; place(bw, bh, x, y);
            panel(x, y, bw, bh);
            // 上にスライド: 上から 前・今・次 の順で上へ動く。下にスライド: 上から 次・今・前 の順で下へ動く
            // 切り替わる時は、それぞれの行が新しい位置へ動く: 次の行は拡大しながら今の行の位置へ、
            // 今の行は縮小しながら前の行の位置へ(前の行は外へ出て、新しい次の行が入ってくる)
            bool down = o.lbSwitch == 2; const double dir = down ? -1 : 1, sS = 0.7; // 前の行・次の行は 70% の大きさ
            double yPrev = down ? hNext + hCur : 0, yCur = down ? hNext : hPrev, yNext = down ? 0 : hPrev + hCur;
            bool showP = !prevTxt.empty(), showN = !nextTxt.empty();
            // 行の中心(表示しない行は枠のすぐ外にあるものとする)
            double cCur = yCur + lh * 0.5;
            double cPrev = showP ? yPrev + lh * 0.4 : (down ? yCur + hCur + lh * 0.4 : yCur - lh * 0.4);
            double cNext = showN ? yNext + lh * 0.4 : (down ? yCur - lh * 0.4 : yCur + hCur + lh * 0.4);
            double u = 1;
            bool sliding = o.lbSwitch > 0 && cur.joined && cur.prev && T >= cur.sw && T < cur.sw + 0.25;
            if (sliding) u = ease((T - cur.sw) / 0.25);
            auto lerp = [&](double a0, double a1) { return a0 + (a1 - a0) * u; };
            dc->PushAxisAlignedClip(D2D1::RectF((float)x, (float)(y + padY * 0.3), (float)(x + bw), (float)(y + bh - padY * 0.3)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            D2D1::Matrix3x2F base = D2D1::Matrix3x2F::Scale((float)kT, (float)kT, D2D1::Point2F((float)(wid / 2), (float)((hPrev + hCur + hNext) / 2)))
                * D2D1::Matrix3x2F::Scale((float)k, (float)k) * D2D1::Matrix3x2F::Translation((float)(x + padX), (float)(y + padY));
            // 中心 cy0 に合わせて作ったものを、中心 cy・拡大率 sc1 で描く変換
            auto at = [&](double cy0, double cy, double sc1) {
                return D2D1::Matrix3x2F::Scale((float)sc1, (float)sc1, D2D1::Point2F(0, (float)cy0)) * D2D1::Matrix3x2F::Translation(0, (float)(cy - cy0)) * base;
            };
            dc->SetTransform(base);
            if (sliding) {
                // 前の行の、さらに前の行: 外へ出る
                if (showP && cur.idx >= 2) {
                    std::wstring t = lineText(&pr.lines[cur.idx - 2]);
                    C.text(f3, C.fit(f3, t, wid), 0, cPrev - dir * lh * 0.8 * u, prevC, al * prevA * (1 - u), 0, shadow, sc, (float)(fs * 0.7));
                }
                // 歌っていた行: 縮小しながら前の行の位置へ(前の行を表示しない時は外へ出る)
                std::wstring t = lineText(cur.prev);
                dc->SetTransform(at(cCur, lerp(cCur, cPrev), lerp(1, sS)));
                C.text(f, C.fit(f, t, wid), 0, cCur, showP ? MixColor(sung, prevC, u) : sung, al * lerp(1, showP ? prevA : 0), 0, shadow, sc, (float)fs);
                dc->SetTransform(base);
            } else if (showP) C.text(f3, C.fit(f3, prevTxt, wid), 0, cPrev, prevC, al * prevA, 0, shadow, sc, (float)(fs * 0.7));
            // 今の行(スライド中は、次の行の位置から拡大しながら来る)
            {
                const double al0 = al;
                D2D1::Matrix3x2F cb = sliding ? at(cCur, lerp(cNext, cCur), lerp(sS, 1)) : base;
                if (sliding) al = al0 * lerp(showN ? nextA : 0, 1);
                dc->SetTransform(cb);
                for (size_t ri = 0; ri < rows.size(); ri++) {
                    auto& r = rows[ri]; double px = 0; double cy = yCur + (ri + 0.5) * lh;
                    for (auto& it : r.items) {
                        px += it.gapBefore;
                        size_t ti = it.tk - L.tokens.data();
                        drawTok(it.txt, it.tw, it.tk->t, tokEnd(L, ti), px, cy, cb);
                        px += it.tw;
                    }
                }
                if (!sec.empty()) {
                    double px = 0, yy = yCur + rows.size() * lh;
                    for (auto& s : sec) { bool on = o.lyrKaraoke && T >= s.at; C.text(f2, s.t, px, yy + lh2 / 2, on ? sung : idle, al * (on ? 0.95 : 0.55), 0, shadow, sc, (float)fs2); px += s.tw + s.sp; }
                }
                al = al0;
                dc->SetTransform(base);
            }
            // 次の行(スライド中は入ってくる)
            if (showN) C.text(f3, C.fit(f3, nextTxt, wid), 0, cNext + (sliding ? dir * lh * 0.8 * (1 - u) : 0), nextC, al * nextA * (sliding ? u : 1), 0, shadow, sc, (float)(fs * 0.7));
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
            dc->PopAxisAlignedClip();
        }
        C.track = 0;
    }

    HRESULT hr = dc->EndDraw();
    dc->SetTarget(nullptr);
    return SUCCEEDED(hr);
}

// 確認用: T 秒の「ノートに追従」の中心(半音)
double FollowCenter(const Project& p, const Opts& o0, double T) {
    std::lock_guard<std::mutex> lk(g_renderMutex);
    Opts o = o0;
    Prepare(g_prepared, p, o);
    const double full = g_prepared.hi - g_prepared.lo + 1, pct = Clamp(o.rangePct, 1, 100);
    o.followRows = pct >= 100 ? full : std::max(1.0, 1 + (full - 1) * (pct - 1) / 99);
    return CameraAt(g_prepared, o, T);
}

// T 秒の絵を dst に描く(ストレートアルファの RGBA、1行 = W*4 バイト)
bool RenderFrame(const Project& p, const Opts& o, double T, int W, int H, uint8_t* dst, std::string& err) {
    std::lock_guard<std::mutex> lk(g_renderMutex);
    if (W <= 0 || H <= 0 || W > 8192 || H > 8192) { err = "画像の大きさが不正です"; return false; }
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!g_device.init(err)) return false;
        if (!g_device.size(W, H, err)) { g_device.reset(); continue; }
        bool ok = DrawFrame(p, o, T, W, H);
        if (!ok) { g_device.reset(); g_prepared = Prepared(); err = "Direct2D の描画に失敗しました"; continue; }
        if (FAILED(g_device.readback->CopyFromBitmap(nullptr, g_device.target.Get(), nullptr))) { err = "描画結果のコピー(CopyFromBitmap)に失敗しました"; g_device.reset(); continue; }
        D2D1_MAPPED_RECT mr{};
        if (FAILED(g_device.readback->Map(D2D1_MAP_OPTIONS_READ, &mr))) { err = "描画結果の読み出し(Map)に失敗しました"; g_device.reset(); continue; }
        for (int y = 0; y < H; y++) {
            const uint8_t* s = mr.bits + (size_t)y * mr.pitch; uint8_t* d = dst + (size_t)y * W * 4;
            for (int x = 0; x < W; x++, s += 4, d += 4) {
                uint8_t a = s[3];
                if (a == 255) { d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255; }
                else if (a == 0) { d[0] = d[1] = d[2] = d[3] = 0; }
                else { d[0] = (uint8_t)std::min(255, (s[2] * 255 + a / 2) / a); d[1] = (uint8_t)std::min(255, (s[1] * 255 + a / 2) / a); d[2] = (uint8_t)std::min(255, (s[0] * 255 + a / 2) / a); d[3] = a; }
            }
        }
        g_device.readback->Unmap();
        err.clear();
        return true;
    }
    if (err.empty()) err = "描画に失敗しました";
    return false;
}

// ================================================================== 歌詞表示(テキスト)
struct RubySeg { std::wstring base, ruby; };
struct TxtLine { double t = -1; std::vector<RubySeg> segs; bool ruby = false; };
// "|漢字<かんじ>"(か ｜漢字《かんじ》)-> 漢字 の上に かんじ のルビ。それ以外の文字はそのまま
static std::vector<RubySeg> ParseRuby(const std::wstring& s) {
    std::vector<RubySeg> out; std::wstring plain;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L'|' || c == L'｜') {
            size_t lt = s.find_first_of(L"<《", i + 1);
            if (lt != std::wstring::npos) {
                size_t gt = s.find(s[lt] == L'<' ? L'>' : L'》', lt + 1);
                if (gt != std::wstring::npos) {
                    if (!plain.empty()) { out.push_back({ plain, L"" }); plain.clear(); }
                    out.push_back({ s.substr(i + 1, lt - i - 1), s.substr(lt + 1, gt - lt - 1) });
                    i = gt; continue;
                }
            }
        }
        plain += c;
    }
    if (!plain.empty()) out.push_back({ plain, L"" });
    return out;
}
// 行頭の時間: "mm:ss"、"m:ss.xx"(か "[mm:ss.xx]")の後に半角か全角のスペース
static bool ParseLineTime(const std::wstring& s0, double& t, size_t& rest) {
    std::wstring s = s0;
    for (auto& c : s) { if (c >= L'０' && c <= L'９') c = (wchar_t)(L'0' + (c - L'０')); else if (c == L'：') c = L':'; else if (c == L'．') c = L'.'; }
    size_t i = 0; bool br = i < s.size() && s[i] == L'['; if (br) i++;
    size_t m0 = i; while (i < s.size() && iswdigit(s[i])) i++;
    if (i == m0 || i - m0 > 3 || i >= s.size() || s[i] != L':') return false;
    int mm = _wtoi(s.substr(m0, i - m0).c_str()); i++;
    size_t s0i = i; while (i < s.size() && iswdigit(s[i])) i++;
    if (i - s0i != 2) return false;
    double ss = _wtoi(s.substr(s0i, 2).c_str());
    if (i < s.size() && s[i] == L'.') { size_t f0 = ++i; while (i < s.size() && iswdigit(s[i])) i++; if (i > f0) ss += _wtof((L"0." + s.substr(f0, i - f0)).c_str()); }
    if (br) { if (i >= s.size() || s[i] != L']') return false; i++; }
    else if (i < s.size() && s[i] != L' ' && s[i] != L'　' && s[i] != L'\t') return false;
    while (i < s.size() && (s[i] == L' ' || s[i] == L'　' || s[i] == L'\t')) i++;
    t = mm * 60 + ss; rest = i; return true;
}
// 1行ずつに分ける。空行も残す(空いた行として表示する。最後の空行は捨てる)
static std::vector<TxtLine> ParseTextLyrics(const std::wstring& text) {
    std::vector<TxtLine> out; size_t p = 0;
    while (p <= text.size()) {
        size_t q = text.find(L'\n', p); if (q == std::wstring::npos) q = text.size();
        std::wstring s = text.substr(p, q - p); p = q + 1;
        while (!s.empty() && (s.back() == L'\r' || iswspace(s.back()) || s.back() == L'　')) s.pop_back();
        size_t a = 0; while (a < s.size() && (iswspace(s[a]) || s[a] == L'　' || s[a] == 0xFEFF)) a++; s = s.substr(a);
        TxtLine L; size_t r = 0; double t;
        if (ParseLineTime(s, t, r)) { L.t = t; s = s.substr(r); }
        L.segs = ParseRuby(s); for (auto& g2 : L.segs) if (!g2.ruby.empty()) L.ruby = true;
        out.push_back(std::move(L));
    }
    while (!out.empty() && out.back().segs.empty() && out.back().t < 0) out.pop_back();
    return out;
}

// 歌詞表示(テキスト) を dst の上に描く(dst = nullptr なら枠が入る大きさを測るだけ)
bool RenderTextLyrics(const std::wstring& text, const TextLyrOpts& o, double T, int index, int W, int H, uint8_t* dst, std::string& err, int* needW, int* needH) {
    std::lock_guard<std::mutex> lk(g_renderMutex);
    if (needW) *needW = 1; if (needH) *needH = 1;
    if (dst && (W <= 0 || H <= 0 || W > 8192 || H > 8192)) { err = "画像の大きさが不正です"; return false; }
    auto lines = ParseTextLyrics(text);
    if (lines.empty()) { err.clear(); return true; }
    const int n = (int)lines.size();
    // 今の行になれる行: 時間指定 = 時間のある行。中間点 = 歌詞のある行と、
    // o.skipBlank より多く並んだ空行(1行分として最初の空行に置く。間奏など)。それ以下の空行の並びは飛ばす
    std::vector<int> sel;
    if (o.timing == 0) { for (int i = 0; i < n; i++) if (lines[i].t >= 0) sel.push_back(i); }
    else for (int i = 0; i < n;) {
        if (!lines[i].segs.empty()) { sel.push_back(i++); continue; }
        int j = i; while (j < n && lines[j].segs.empty()) j++;
        if (j - i > std::max(0, o.skipBlank)) sel.push_back(i);
        i = j;
    }
    // 時間指定: t 以前で一番遅い時間の行(-1 = 最初の時間より前)
    auto pickT = [&](double t) { int r = -1; double best = -1e300; for (int i : sel) if (lines[i].t <= t && lines[i].t >= best) { best = lines[i].t; r = i; } return r; };
    int cur = -1, from = -1; double since = -1;
    if (o.timing == 0) {
        cur = pickT(T);
        if (cur >= 0) { since = T - lines[cur].t; from = pickT(lines[cur].t - 1e-6); }
    } else if (!sel.empty()) {
        // 最初の中間点で1行目(開始点〜最初の中間点は1行目の前)
        int k = index - 1, last = (int)sel.size() - 1;
        cur = k < 0 ? -1 : sel[std::min(k, last)];
        from = k > last ? cur : (k - 1 < 0 ? -1 : sel[k - 1]);
        since = o.since;
    }
    if (from == cur) since = -1;
    // 今の行の位置(行の番号。1行目より前はその1つ上)
    const double base = (sel.empty() ? 0 : sel[0]) - 1;
    auto rowPos = [&](int r) { return r >= 0 ? (double)r : base; };
    double P = rowPos(cur);
    if (o.slide == 1 && since >= 0 && o.slideT > 0 && since < o.slideT) {
        double u = Clamp(since / o.slideT, 0, 1); u = 1 - (1 - u) * (1 - u) * (1 - u); // ease out
        P = rowPos(from) + (P - rowPos(from)) * u;
    }
    const int prevN = std::max(0, o.prev), nextN = std::max(0, o.next);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!g_device.init(err)) return false;
        if (dst && !g_device.size(W, H, err)) { g_device.reset(); continue; }
        auto dc = g_device.dc.Get();
        Ctx C{ dc, g_device.brush.Get(), &g_device };
        const double fs = std::max(4.0, o.size), rfs = fs * 0.5;
        auto f = g_device.fmt(o.font, o.weight, (float)fs), fr = g_device.fmt(o.font, o.weight, (float)rfs);
        C.track = o.track; // 字間
        const double kT = Clamp(o.textPct, 5, 400) / 100; // 文字サイズ: 同じ枠の中で、文字をこの割合(%)の大きさで描く
        // 枠の大きさは変えない: 幅は歌詞全体で一番長い行、高さは表示する行数
        bool anyRuby = false; for (auto& L : lines) if (L.ruby) anyRuby = true;
        const double rubyH = anyRuby ? rfs * 1.15 : 0, lineH = std::max(fs * 0.3, fs * 1.3 + rubyH + o.lineGap), pad = fs * 0.45;
        // 部分ごとの幅: 文字とルビの広い方
        struct Part { const RubySeg* s; double w, bw, rw; };
        std::vector<std::vector<Part>> parts(n); std::vector<double> lw(n, 0); double maxW = fs;
        for (int i = 0; i < n; i++) {
            for (auto& sg : lines[i].segs) { double bw = C.textW(f, sg.base), rw = sg.ruby.empty() ? 0 : C.textW(fr, sg.ruby); double pw = std::max(bw, rw); parts[i].push_back({ &sg, pw, bw, rw }); lw[i] += pw; }
            maxW = std::max(maxW, lw[i]);
        }
        const double bw = maxW + pad * 2, bh = (prevN + 1 + nextN) * lineH + pad * 2;
        // 測るだけの時: 枠(と文字の影、余白)が入る画像の大きさ
        if (!dst) { if (needW) *needW = std::min(8192, (int)ceil(bw + o.margin * 2) + 4); if (needH) *needH = std::min(8192, (int)ceil(bh + o.margin * 2) + 4); err.clear(); return true; }
        // 枠の中心は、画像の中心から (x, y) ずらした所
        const double x = W / 2.0 + o.x - bw / 2, y = H / 2.0 + o.y - bh / 2;
        const RGB tc = FromColorCode((uint32_t)std::max<int64_t>(0, o.textC));
        dc->SetTarget(g_device.target.Get());
        dc->BeginDraw();
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        if (o.box && o.boxA > 0 && !o.onlyCur) C.fillRR(x, y, bw, bh, fs * 0.35, o.boxC >= 0 ? FromColorCode((uint32_t)o.boxC) : HexColor("#101018"), o.boxA / 100);
        const double sc = fs / 40, oa = Clamp(o.otherA / 100, 0, 1);
        // 行は枠の中をスライドする(枠の端で切る)。行 P が今の行の位置に来る
        dc->PushAxisAlignedClip(D2D1::RectF((float)x, (float)y, (float)(x + bw), (float)(y + bh)), D2D1_ANTIALIAS_MODE_ALIASED);
        const double top0 = y + pad + (prevN - P) * lineH;
        for (int i = std::max(0, (int)floor(P) - prevN - 1); i <= std::min(n - 1, (int)ceil(P) + nextN + 1); i++) {
            if (lines[i].segs.empty()) continue;
            if (o.onlyCur && i != cur) continue;
            double top = top0 + i * lineH + o.lineGap / 2; // 行間 は上と下に半分ずつ
            double px = o.align == 2 ? x + bw - pad - lw[i] : o.align == 1 ? x + (bw - lw[i]) / 2 : x + pad;
            // 今の行はそのまま、ほかの行は薄く(スライド中は混ぜる)
            double nr = cur >= 0 ? Clamp(1 - fabs(i - P), 0, 1) : 0;
            if (i == cur && o.onlyCur) nr = 1;
            // 今の行から1行離れるごとに o.decay % ずつ薄くする
            double dimA = oa * pow(Clamp(1 - o.decay / 100, 0, 1), std::max(0.0, fabs(i - P) - 1));
            double al = dimA + (1 - dimA) * nr;
            // 表示する行の外に出ていく行はフェードアウトする
            double rel = i - P;
            if (rel < -prevN) al *= Clamp(1 - (-prevN - rel), 0, 1);
            if (rel > nextN) al *= Clamp(1 - (rel - nextN), 0, 1);
            if (al <= 0.003) continue;
            // 文字サイズ: 行の基準(左・中央・右)と行の縦の中心を中心に拡大縮小する
            double ax = o.align == 2 ? x + bw - pad : o.align == 1 ? x + bw / 2 : x + pad;
            dc->SetTransform(D2D1::Matrix3x2F::Scale((float)kT, (float)kT, D2D1::Point2F((float)ax, (float)(top + (lineH - o.lineGap) / 2))));
            for (auto& pt : parts[i]) {
                C.text(f, pt.s->base, px + (pt.w - pt.bw) / 2, top + rubyH + fs * 0.65, tc, al, 0, !o.box && !o.onlyCur, sc, (float)fs);
                if (!pt.s->ruby.empty()) C.text(fr, pt.s->ruby, px + (pt.w - pt.rw) / 2, top + rubyH * 0.5, tc, al, 0, !o.box && !o.onlyCur, sc, (float)rfs);
                px += pt.w;
            }
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
        }
        dc->PopAxisAlignedClip();
        if (FAILED(dc->EndDraw())) { dc->SetTarget(nullptr); g_device.reset(); g_prepared = Prepared(); err = "Direct2D の描画に失敗しました"; continue; }
        dc->SetTarget(nullptr);
        if (FAILED(g_device.readback->CopyFromBitmap(nullptr, g_device.target.Get(), nullptr))) { err = "描画結果のコピー(CopyFromBitmap)に失敗しました"; g_device.reset(); continue; }
        D2D1_MAPPED_RECT mr{};
        if (FAILED(g_device.readback->Map(D2D1_MAP_OPTIONS_READ, &mr))) { err = "描画結果の読み出し(Map)に失敗しました"; g_device.reset(); continue; }
        // オブジェクトの画像の上に重ねる(どちらもストレートアルファ。描いた絵は乗算済み)
        for (int yy = 0; yy < H; yy++) {
            const uint8_t* s = mr.bits + (size_t)yy * mr.pitch; uint8_t* d = dst + (size_t)yy * W * 4;
            for (int xx = 0; xx < W; xx++, s += 4, d += 4) {
                int sa = s[3]; if (sa == 0) continue;
                double fa = sa / 255.0, da = d[3] / 255.0, oa = fa + da * (1 - fa);
                double src[3] = { s[2] / 255.0, s[1] / 255.0, s[0] / 255.0 };
                for (int c = 0; c < 3; c++) d[c] = (uint8_t)std::lround(Clamp((src[c] + d[c] / 255.0 * da * (1 - fa)) / oa, 0, 1) * 255);
                d[3] = (uint8_t)std::lround(oa * 255);
            }
        }
        g_device.readback->Unmap();
        err.clear();
        return true;
    }
    if (err.empty()) err = "描画に失敗しました";
    return false;
}

} // namespace uv
