// Utamite - プロジェクトファイル(PF)の解析
// UtaViewer (https://github.com/ryder-flyder/utaviewer, MIT License, (c) 2026 ryderflyder) の parsers.js を元にしています。
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "model.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <fstream>
#include <sstream>
#include <limits>

#include "../third_party/json.hpp"
#include "../third_party/pugixml/pugixml.hpp"
#include "../third_party/miniz/miniz.h"
#define RYML_SINGLE_HDR_DEFINE_NOW
#include "../third_party/ryml_all.hpp"

using json = nlohmann::json;

namespace uv {

static const double kBlick = 705600000.0;   // Synthesizer V の時間の単位(1拍 = 705600000)
static const double kNaN = std::numeric_limits<double>::quiet_NaN();
static const double kInf = std::numeric_limits<double>::infinity();

// 利用者にそのまま見せる解析エラー(それ以外の例外は「〜ではないか、ファイルが壊れています」に包む)
struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ------------------------------------------------------------------ 文字列
std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
// UTF-8 の文字列を UTF-16(Windows API 用)にする
std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
// ファイルの文字列を UTF-8 にする(UTF-8 として読めなければ Shift_JIS として読む)
std::string DecodeText(const std::string& bytes) {
    std::string b = bytes;
    if (b.size() >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB && (unsigned char)b[2] == 0xBF) b = b.substr(3);
    if (b.empty()) return b;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b.data(), (int)b.size(), nullptr, 0) > 0) return b;
    int n = MultiByteToWideChar(932, 0, b.data(), (int)b.size(), nullptr, 0);
    if (n <= 0) return b;
    std::wstring w(n, L'\0');
    MultiByteToWideChar(932, 0, b.data(), (int)b.size(), w.data(), n);
    return ToUtf8(w);
}
// 前後の空白を取る
static std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}
// 前後の空白(全角の空白も)を取る
static std::wstring TrimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) a++;
    while (b > a && iswspace(s[b - 1])) b--;
    return s.substr(a, b - a);
}
// 英字を小文字にする
static std::string ToLower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
// 大文字小文字を区別せずに、s が suffix で終わっているか
static bool EndsWithNoCase(const std::string& s, const std::string& suf) {
    if (s.size() < suf.size()) return false;
    return ToLower(s.substr(s.size() - suf.size())) == ToLower(suf);
}
// 文字列を数値にする(数値でなければ d、省略時は NaN)
static double ToNumber(const std::string& s, double d = kNaN) {
    std::string t = Trim(s);
    if (t.empty()) return d;
    char* e = nullptr;
    double v = strtod(t.c_str(), &e);
    if (e == t.c_str()) return d;
    return v;
}
// parseInt と同じ: 先頭の整数、無ければ NaN
static double ToInt(const std::string& s) {
    std::string t = Trim(s);
    char* e = nullptr;
    long long v = strtoll(t.c_str(), &e, 10);
    if (e == t.c_str()) return kNaN;
    return (double)v;
}
// v が有効な数値(0 以外)なら v、そうでなければ d
static double OrDefault(double v, double d) { return (std::isfinite(v) && v != 0) ? v : d; } // JS の `v || d` と同じ(数値用)
// 文字列を区切り文字で分ける
static std::vector<std::string> SplitString(const std::string& s, char sep) {
    std::vector<std::string> out; std::string cur;
    for (char c : s) { if (c == sep) { out.push_back(cur); cur.clear(); } else cur += c; }
    out.push_back(cur);
    return out;
}

// ------------------------------------------------------------------ テンポ
TempoMap MakeTempoMap(std::vector<std::pair<double, double>> list, double res) {
    std::vector<std::pair<double, double>> l;
    for (auto& t : list) if (std::isfinite(t.second) && t.second > 0) l.push_back(t);
    std::stable_sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.first < b.first; });
    if (l.empty()) l.push_back({ 0, 120 });
    if (l[0].first > 0) l.insert(l.begin(), { 0, l[0].second });
    TempoMap tm; tm.res = res;
    double sec = 0;
    for (size_t i = 0; i < l.size(); i++) {
        if (i > 0) { auto& p = l[i - 1]; sec += (l[i].first - p.first) / res * 60 / p.second; }
        tm.segs.push_back({ l[i].first, sec, l[i].second });
    }
    return tm;
}
double TempoMap::t2s(double tick) const {
    if (segs.empty()) return tick / res * 0.5;
    // 二分探索: tick 以下で一番後ろの区間
    size_t lo = 0, hi = segs.size();
    while (hi - lo > 1) { size_t m = (lo + hi) / 2; if (segs[m].tick <= tick) lo = m; else hi = m; }
    const auto& s = segs[lo];
    return s.sec + (tick - s.tick) / res * 60 / s.bpm;
}
double TempoMap::s2t(double s) const {
    if (segs.empty()) return s * 2 * res;
    size_t lo = 0, hi = segs.size();
    while (hi - lo > 1) { size_t m = (lo + hi) / 2; if (segs[m].sec <= s) lo = m; else hi = m; }
    const auto& g = segs[lo];
    return g.tick + (s - g.sec) * g.bpm / 60 * res;
}

// ------------------------------------------------------------------ カーブ
static double EaseByShape(char shape, double u) {
    switch (shape) {
    case 'm': return (1 - cos(3.14159265358979323846 * u)) / 2; // ファイルの読み込み
    case 'i': return u * u;
    case 'o': return 1 - (1 - u) * (1 - u);
    default: return u;
    }
}
// カーブの補間の種類("linear" など)を1文字の記号にする
static char ShapeCode(const std::string& s) {
    if (s == "io") return 'm';
    if (s == "i") return 'i';
    if (s == "o") return 'o';
    if (s == "l") return 'l';
    return 'l';
}
// 点の並び(時刻と値)から、点の間を補間したピッチのずれを作る
static OffsetFn MakePointsOffset(std::vector<double> xs, std::vector<double> ys, std::vector<char> shapes, bool zeroEnds) {
    size_t n = xs.size(); if (!n) return {};
    return [xs = std::move(xs), ys = std::move(ys), shapes = std::move(shapes), zeroEnds, n](double t) -> double {
        if (t <= xs[0]) return zeroEnds ? 0 : ys[0];
        if (t >= xs[n - 1]) return zeroEnds ? 0 : ys[n - 1];
        size_t lo = 0, hi = n - 1;
        while (hi - lo > 1) { size_t m = (lo + hi) >> 1; if (xs[m] <= t) lo = m; else hi = m; }
        double d = xs[hi] - xs[lo]; if (d == 0) d = 1e-9;
        double u = (t - xs[lo]) / d;
        char sh = lo < shapes.size() ? shapes[lo] : 'l';
        return ys[lo] + (ys[hi] - ys[lo]) * EaseByShape(sh, u);
    };
}
// 点の並びから、次の点まで値が変わらない(階段状の)ピッチのずれを作る
static OffsetFn MakeStepOffset(std::vector<double> xs, std::vector<double> ys) {
    size_t n = xs.size(); if (!n) return {};
    return [xs = std::move(xs), ys = std::move(ys), n](double t) -> double {
        if (t < xs[0]) return 0;
        size_t lo = 0, hi = n - 1;
        while (lo < hi) { size_t m = (lo + hi + 1) >> 1; if (xs[m] <= t) lo = m; else hi = m - 1; }
        return ys[lo];
    };
}
struct Vib { double length = kNaN, period = kNaN, depth = kNaN, in = kNaN, out = kNaN; };
// ノートのビブラートをピッチのずれにする
static OffsetFn MakeVibrato(double t0, double t1, Vib v) {
    if (!(std::isfinite(v.length) && v.length != 0) || !(std::isfinite(v.depth) && v.depth != 0)) return {};
    double len = (t1 - t0) * v.length / 100; if (len <= 0) return {};
    double vs = t1 - len, per = OrDefault(v.period, 175) / 1000;
    double fi = len * (std::isnan(v.in) ? 10 : v.in) / 100, fo = len * (std::isnan(v.out) ? 10 : v.out) / 100;
    double depth = v.depth;
    return [=](double t) -> double {
        if (t < vs || t > t1) return 0;
        double e = 1, a = t - vs, b = t1 - t;
        if (fi > 0 && a < fi) e = a / fi;
        if (fo > 0 && b < fo) e = std::min(e, b / fo);
        return depth / 100 * e * sin(2 * 3.14159265358979323846 * a / per);
    };
}

// ノートを作る(ピッチのずれを足してピッチカーブにする)
Note MakeNote(double t0, double t1, double pitch, const std::string& lyric, const std::vector<OffsetFn>& offs) {
    Note n; n.t0 = t0; n.t1 = std::max(t1, t0 + 0.01); n.pitch = pitch; n.lyric = lyric;
    std::vector<const OffsetFn*> fs;
    for (auto& f : offs) if (f) fs.push_back(&f);
    if (!fs.empty()) {
        double a = t0 - 0.05, step = 0.005;
        size_t len = (size_t)std::max(2.0, std::ceil((n.t1 - a) / step) + 1);
        std::vector<float> v(len); bool any = false;
        for (size_t i = 0; i < len; i++) {
            double o = 0, t = a + i * step;
            for (auto f : fs) { double x = (*f)(t); if (std::isfinite(x)) o += x; }
            if (std::abs(o) > 1e-4) any = true;
            v[i] = (float)(pitch + o);
        }
        if (any) { n.curve.a = a; n.curve.step = step; n.curve.v = std::move(v); }
    }
    return n;
}

// ピッチベンドは [tick, -8192〜8191]。途中で変わるベンド幅をかける
static OffsetFn MakeBendOffset(const TempoMap& tm, double base, std::vector<std::pair<double, double>> bends, std::vector<std::pair<double, double>> sens) {
    if (bends.empty()) return {};
    std::stable_sort(bends.begin(), bends.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::stable_sort(sens.begin(), sens.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<double> xs, ys; int si = -1;
    for (auto& [tk, v] : bends) {
        while (si + 1 < (int)sens.size() && sens[si + 1].first <= tk) si++;
        xs.push_back(tm.t2s(base + tk)); ys.push_back(v / 8192 * (si >= 0 ? sens[si].second : 2));
    }
    // 値は次のイベントまで続く。細かく並んだ所(描いたカーブ)は、階段に見えないように直線でつなぐ
    size_t n = xs.size();
    return [xs = std::move(xs), ys = std::move(ys), n](double t) -> double {
        if (t < xs[0]) return 0;
        size_t lo = 0, hi = n - 1;
        while (lo < hi) { size_t m = (lo + hi + 1) >> 1; if (xs[m] <= t) lo = m; else hi = m - 1; }
        if (lo + 1 < n) { double d = xs[lo + 1] - xs[lo]; if (d > 0 && d <= 0.06) return ys[lo] + (ys[lo + 1] - ys[lo]) * (t - xs[lo]) / d; }
        return ys[lo];
    };
}

// ------------------------------------------------------------------ 歌詞
static std::string CleanLyric(const std::string& s0) {
    std::string s = Trim(s0);
    if ((s.size() == 1 || (s.size() == 2 && s[1] == '~')) && (s[0] == '+' || s[0] == '-')) return s.substr(0, 1);
    return s;
}
// 休符の歌詞か(r か R)
static bool IsRestLyric(const std::string& s) { std::string t = Trim(s); return t == "r" || t == "R"; }

static const std::wregex& reBreath() { static std::wregex r(L"^(?:[aiueonN]?(?:息|吸)|ブレス|息継ぎ|br\\d*|breath)$", std::regex::icase | std::regex::ECMAScript); return r; }
static const std::wregex& reRest() { static std::wregex r(L"^(?:r|x|息|吸|ブレス|息継ぎ|br\\d*|breath|sil|pau|cl|[-－]{2,}|[・･…\\.。、,]+)$", std::regex::icase | std::regex::ECMAScript); return r; }
static const std::wregex& rePre() { static std::wregex r(L"^(?:[aiueo]|n|ng|m|N|ん|ン|[あいうえおアイウエオ]|[-－ー]|r|R|息|吸)$", std::regex::ECMAScript); return r; }
static const std::wregex& reCons() { static std::wregex r(L"^(?:[kgsztdnhbpmyrwfvj]|ch|sh|ts|ny|hy|ky|gy|by|py|my|ry|dz|dj|kw|gw|ng|th|c|l|q|x|ʃ|ɕ|ʒ|ʤ|ɲ|ɾ|ŋ)$", std::regex::icase | std::regex::ECMAScript); return r; }

// 記号だけの歌詞か
static bool IsAllPunct(const std::wstring& w) {
    if (w.empty()) return false;
    std::vector<WORD> t(w.size());
    if (!GetStringTypeW(CT_CTYPE1, w.data(), (int)w.size(), t.data())) return false;
    for (size_t i = 0; i < w.size(); i++) {
        wchar_t c = w[i];
        bool sym = (t[i] & C1_PUNCT) || (c >= 0x2190 && c <= 0x2BFF) || (c >= 0x3000 && c <= 0x303F) || (c >= 0xFF01 && c <= 0xFF0F);
        if (!sym) return false;
    }
    return true;
}

// UTAU の歌詞を読む(記号を取り除き、歌詞・伸ばし・つなぎ・休符を見分ける)
static ULyric UtauLyric(const std::string& raw) {
    std::wstring s;
    for (wchar_t c : FromUtf8(raw)) if (!wcschr(L"↑↓⇧⇩↗↘", c)) s += c;
    size_t q = 0; while (q < s.size() && (s[q] == L'?' || s[q] == L'？')) q++;
    s = TrimW(s.substr(q));
    if (s.empty()) return { "", "rest" };
    if ((s.size() == 1 || (s.size() == 2 && s[1] == L'~')) && wcschr(L"+-~ー", s[0])) return { ToUtf8(s.substr(0, 1)), "hold" };
    if (s.size() >= 2 && wcschr(L"[(<（【《", s[0]) && wcschr(L"])>）】》", s.back())) return { "", "rest" };
    std::vector<std::wstring> tok;
    {
        std::wstringstream ss(s); std::wstring x;
        while (ss >> x) {
            size_t u = x.find_first_of(L"_＿"); if (u != std::wstring::npos) x = x.substr(0, u);
            // 末尾の音名(A4 / C#5 など。前に1文字以上ある時)
            if (x.size() >= 3 && iswdigit(x.back())) {
                size_t p = x.size() - 1;
                size_t k = p; if (k > 0 && (x[k - 1] == L'#' || x[k - 1] == L'♯')) k--;
                if (k > 0 && x[k - 1] >= L'A' && x[k - 1] <= L'G' && k - 1 >= 1) x = x.substr(0, k - 1);
            } else if (x.size() == 2 && iswdigit(x[1])) {
                // "A4" だけの時: 音名の前に文字が無いので消さない
            }
            // 数字以外の後ろに付いた1〜2桁の数字
            size_t nd = 0; while (nd < x.size() && iswdigit(x[x.size() - 1 - nd])) nd++;
            if ((nd == 1 || nd == 2) && nd < x.size()) x = x.substr(0, x.size() - nd);
            if (!x.empty()) tok.push_back(x);
        }
    }
    for (auto& x : tok) if (std::regex_match(x, reBreath())) return { "", "rest" };
    if (tok.empty()) return { "", "rest" };
    if (tok.size() == 1) {
        auto& w = tok[0];
        if (std::regex_match(w, reRest()) || std::regex_match(w, reBreath()) || IsAllPunct(w)) return { "", "rest" };
        return { ToUtf8(w), "lyric" };
    }
    auto& last = tok.back(); auto& first = tok[0];
    if (std::regex_match(last, reRest())) return { "", "conn" };
    if (std::regex_match(last, reCons()) && (std::regex_match(first, rePre()) || std::regex_match(first, reCons()))) return { "", "conn" };
    size_t i = 0; while (i < tok.size() - 1 && (std::regex_match(tok[i], rePre()) || std::regex_match(tok[i], reRest()))) i++;
    std::wstring rest;
    for (size_t k = i; k < tok.size(); k++) { if (k > i) rest += L' '; rest += tok[k]; }
    if (std::regex_match(rest, reCons())) return { "", "conn" };
    return { ToUtf8(rest), "lyric" };
}

// テンポの位置を pre tick 分ずらす
static std::vector<std::pair<double, double>> ShiftTempos(std::vector<std::pair<double, double>> list, double pre) {
    if (!pre) return list;
    std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.first < b.first; });
    bool has = false; double cur = 0; std::vector<std::pair<double, double>> out;
    for (auto& t : list) { if (t.first <= pre) { cur = t.second; has = true; } else out.push_back({ t.first - pre, t.second }); }
    if (has) out.insert(out.begin(), { 0, cur });
    return out;
}

// ノートを時間の順に並べる
static void SortNotes(std::vector<Note>& v) { std::stable_sort(v.begin(), v.end(), [](const Note& a, const Note& b) { return a.t0 < b.t0; }); }
// トラックの名前(無ければ "Track 番号")
static std::string TrackName(const std::string& n, size_t i) { return n.empty() ? "Track " + std::to_string(i + 1) : n; }

// ------------------------------------------------------------------ USTX (YAML)
static void RymlError(const char* msg, size_t len, ryml::Location, void*) {
    throw std::runtime_error(std::string("YAML の読み込みエラー: ") + std::string(msg, len));
}
struct Y {
    ryml::ConstNodeRef n;
    bool ok() const { return !n.invalid() && n.readable(); }
    Y operator[](const char* k) const {
        if (!ok() || !n.is_map()) return { ryml::ConstNodeRef() };
        auto key = ryml::to_csubstr(k);
        if (!n.has_child(key)) return { ryml::ConstNodeRef() };
        return { n[key] };
    }
    bool isSeq() const { return ok() && n.is_seq(); }
    bool isMap() const { return ok() && n.is_map(); }
    std::string str(const std::string& d = "") const {
        if (!ok() || !n.has_val()) return d;
        if (n.val_is_null()) return d;
        auto v = n.val(); return std::string(v.str ? v.str : "", v.len);
    }
    double num(double d = kNaN) const { if (!ok() || !n.has_val()) return d; return ToNumber(str(), d); }
    std::vector<Y> items() const { std::vector<Y> r; if (ok() && (n.is_seq() || n.is_map())) for (auto c : n.children()) r.push_back({ c }); return r; }
};

// OpenUtau の .ustx を読む
static std::shared_ptr<Project> ParseUstx(const std::string& text) {
    static bool cb = false;
    if (!cb) { ryml::set_callbacks(ryml::Callbacks(nullptr, nullptr, nullptr, RymlError)); cb = true; }
    ryml::Tree tree = ryml::parse_in_arena(ryml::to_csubstr(text));
    Y y{ tree.crootref() };
    if (!y.isMap()) throw ParseError("USTX ファイルではありません");
    double res = OrDefault(y["resolution"].num(), 480);
    std::vector<std::pair<double, double>> tempos;
    for (auto& t : y["tempos"].items()) tempos.push_back({ OrDefault(t["position"].num(), 0), t["bpm"].num() });
    if (tempos.empty()) tempos.push_back({ 0, OrDefault(y["bpm"].num(), 120) });
    auto P = std::make_shared<Project>();
    P->fmt = "USTX"; P->title = y["name"].str();
    P->tm = MakeTempoMap(tempos, res);
    const TempoMap& tm = P->tm;
    auto& tracks = P->tracks;
    size_t i = 0;
    // OpenUtau のトラックの色(名前から。ThemeManager.TrackColors の、ノートに使う色)
    static const std::map<std::string, int64_t> OU_COLORS = {
        { "Pink", 0xF06292 }, { "Red", 0xEF5350 }, { "Orange", 0xFF8A65 }, { "Yellow", 0xFBC02D }, { "Light Green", 0xCDDC39 },
        { "Green", 0x66BB6A }, { "Light Blue", 0x4FC3F7 }, { "Blue", 0x4EA6EA }, { "Purple", 0xBA68C8 },
        { "Pink2", 0xE91E63 }, { "Red2", 0xD32F2F }, { "Orange2", 0xFF5722 }, { "Yellow2", 0xFF8F00 }, { "Light Green2", 0xAFB42B },
        { "Green2", 0x2E7D32 }, { "Light Blue2", 0x1976D2 }, { "Blue2", 0x3949AB }, { "Purple2", 0x7B1FA2 },
    };
    for (auto& t : y["tracks"].items()) {
        tracks.push_back({ TrackName(t["track_name"].str(), i), {} });
        auto c = OU_COLORS.find(t["track_color"].str()); if (c != OU_COLORS.end()) tracks.back().color = c->second;
        i++;
    }
    for (auto& p : y["voice_parts"].items()) {
        size_t ti = (size_t)std::max(0.0, OrDefault(p["track_no"].num(), 0));
        while (tracks.size() <= ti) tracks.push_back({ "Track " + std::to_string(tracks.size() + 1), {} });
        double pos = OrDefault(p["position"].num(), 0);
        OffsetFn pdf;
        for (auto& c : p["curves"].items()) {
            if (c["abbr"].str() != "pitd") continue;
            auto xs = c["xs"].items(), ys = c["ys"].items();
            if (!xs.empty()) {
                std::vector<double> X, Yv;
                for (size_t k = 0; k < xs.size(); k++) { X.push_back(tm.t2s(pos + xs[k].num(0))); Yv.push_back((k < ys.size() ? ys[k].num(0) : 0) / 100); }
                pdf = MakePointsOffset(X, Yv, {}, true);
            }
            break;
        }
        for (auto& n : p["notes"].items()) {
            double a = pos + OrDefault(n["position"].num(), 0), t0 = tm.t2s(a), t1 = tm.t2s(a + OrDefault(n["duration"].num(), 0));
            std::vector<OffsetFn> offs{ pdf };
            auto pts = n["pitch"]["data"].items();
            if (!pts.empty()) {
                std::vector<double> X, Yv; std::vector<char> S;
                for (auto& q : pts) { X.push_back(t0 + OrDefault(q["x"].num(), 0) / 1000); Yv.push_back(OrDefault(q["y"].num(), 0) / 10); std::string sh = q["shape"].str(); S.push_back(ShapeCode(sh.empty() ? "io" : sh)); }
                offs.push_back(MakePointsOffset(X, Yv, S, false));
            }
            auto vb = n["vibrato"];
            if (vb.isMap() && vb["length"].num(0) > 0) {
                Vib v; v.length = vb["length"].num(); v.period = vb["period"].num(); v.depth = vb["depth"].num(); v.in = vb["in"].num(); v.out = vb["out"].num();
                offs.push_back(MakeVibrato(t0, t1, v));
            }
            std::string lyric = n["lyric"].str();
            bool rest = IsRestLyric(lyric);
            Note nn = MakeNote(t0, t1, n["tone"].num(60), rest ? "R" : CleanLyric(lyric), offs);
            if (rest) nn.rest = true;
            nn.hasU = true; nn.uk = UtauLyric(lyric); nn.uOld = nn.lyric; nn.uOldRest = rest;
            tracks[ti].notes.push_back(std::move(nn));
        }
    }
    return P;
}

// ------------------------------------------------------------------ UST
static std::shared_ptr<Project> ParseUst(const std::string& bytes) {
    std::string text = DecodeText(bytes);
    struct Sec { std::string id; std::map<std::string, std::string> kv; };
    std::vector<Sec> secs; Sec* cur = nullptr;
    std::istringstream ss(text); std::string raw;
    while (std::getline(ss, raw)) {
        std::string line = Trim(raw);
        if (line.size() > 3 && line[0] == '[' && line[1] == '#' && line.back() == ']') { secs.push_back({ line.substr(2, line.size() - 3), {} }); cur = &secs.back(); }
        else if (cur) { size_t i = line.find('='); if (i != std::string::npos && i > 0) cur->kv[line.substr(0, i)] = line.substr(i + 1); }
    }
    const Sec* setting = nullptr; for (auto& s : secs) if (s.id == "SETTING") { setting = &s; break; }
    auto kv = [](const Sec& s, const char* k) -> std::string { auto it = s.kv.find(k); return it == s.kv.end() ? "" : it->second; };
    double bpm0 = setting ? OrDefault(ToNumber(kv(*setting, "Tempo")), 120) : 120, res = 480;
    std::vector<std::pair<double, double>> tempos{ { 0, bpm0 } };
    struct Raw { double tick, len; const Sec* s; };
    std::vector<Raw> raws; double tick = 0;
    for (auto& s : secs) {
        if (s.id.empty() || !std::all_of(s.id.begin(), s.id.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
        double len = OrDefault(ToInt(kv(s, "Length")), 0);
        double tp = ToNumber(kv(s, "Tempo")); if (tp > 0) tempos.push_back({ tick, tp });
        raws.push_back({ tick, len, &s }); tick += len;
    }
    auto P = std::make_shared<Project>(); P->fmt = "UST"; P->title = setting ? kv(*setting, "ProjectName") : "";
    P->tm = MakeTempoMap(tempos, res); const TempoMap& tm = P->tm;
    Track tr{ "UST notes", {} };
    for (auto& r : raws) {
        const Sec& s = *r.s; std::string rawL = Trim(kv(s, "Lyric"));
        if (rawL.empty() || IsRestLyric(rawL)) continue;
        std::vector<std::string> tok; { std::istringstream t(rawL); std::string x; while (t >> x) tok.push_back(x); }
        std::string lyr0 = tok.size() > 1 ? (IsRestLyric(tok.back()) ? tok[0] : tok.back()) : rawL;
        std::string lyr = CleanLyric(lyr0);
        double t0 = tm.t2s(r.tick), t1 = tm.t2s(r.tick + r.len);
        std::vector<OffsetFn> offs;
        std::string pbw = Trim(kv(s, "PBW"));
        if (!pbw.empty()) {
            std::string pbs = kv(s, "PBS"); if (pbs.empty()) pbs = "0";
            auto parts = SplitString(pbs, ';');
            double x0 = OrDefault(ToNumber(parts[0]), 0), y0 = parts.size() > 1 ? OrDefault(ToNumber(parts[1]), 0) : 0;
            std::vector<double> ws, yy; std::vector<std::string> ms;
            for (auto& v : SplitString(pbw, ',')) ws.push_back(OrDefault(ToNumber(v), 0));
            for (auto& v : SplitString(kv(s, "PBY"), ',')) yy.push_back(OrDefault(ToNumber(v), 0));
            ms = SplitString(kv(s, "PBM"), ',');
            std::vector<double> xs{ x0 }, ys{ y0 / 10 }; std::vector<char> sh;
            for (size_t i = 0; i < ws.size(); i++) {
                xs.push_back(xs[i] + ws[i]);
                ys.push_back(i < ws.size() - 1 ? (i < yy.size() ? yy[i] : 0) / 10 : 0);
                std::string m = i < ms.size() ? Trim(ms[i]) : "";
                sh.push_back(m == "" ? 'm' : m == "s" ? 'l' : m == "r" ? 'i' : m == "j" ? 'o' : 'm');
            }
            for (auto& x : xs) x = t0 + x / 1000;
            offs.push_back(MakePointsOffset(xs, ys, sh, false));
        }
        std::string vbr = kv(s, "VBR");
        if (!vbr.empty()) {
            auto v = SplitString(vbr, ',');
            auto g = [&](size_t i) { return i < v.size() ? ToNumber(v[i]) : kNaN; };
            Vib vb; vb.length = g(0); vb.period = g(1); vb.depth = g(2); vb.in = g(3); vb.out = g(4);
            offs.push_back(MakeVibrato(t0, t1, vb));
        }
        double nn_ = ToInt(kv(s, "NoteNum"));
        Note nn = MakeNote(t0, t1, OrDefault(nn_, 60), lyr, offs);
        nn.hasU = true; nn.uk = UtauLyric(rawL); nn.uOld = nn.lyric; nn.uOldRest = false;
        // エンベロープ: p1,p2,p3,v1,v2,v3,v4,%,p4,p5,v5(ミリ秒と%)。p1・p2 は頭から、p3・p4 は終わりから、p5 は p2 の後ろ
        {
            std::string envText = Trim(kv(s, "Envelope"));
            if (envText.empty()) envText = "0,5,35,0,100,100,0"; // UTAU の初期値
            auto f = SplitString(envText, ',');
            auto num = [&](size_t i, double d) { double v = i < f.size() ? ToNumber(Trim(f[i])) : kNaN; return std::isfinite(v) ? v : d; };
            double pre = ToNumber(Trim(kv(s, "PreUtterance")));
            double start = t0 - (std::isfinite(pre) ? pre / 1000 : 0); // 先行発声が書いてある時だけ左にずらす
            double p1 = num(0, 0), p2 = num(1, 5), p3 = num(2, 35), p4 = num(8, 0), p5 = num(9, kNaN);
            double a1 = start + p1 / 1000, a2 = a1 + p2 / 1000, a4 = t1 - p4 / 1000, a3 = a4 - p3 / 1000;
            nn.env.push_back({ a1, num(3, 0) });
            nn.env.push_back({ a2, num(4, 100) });
            if (std::isfinite(p5)) nn.env.push_back({ a2 + p5 / 1000, num(10, 100) });
            nn.env.push_back({ a3, num(5, 100) });
            nn.env.push_back({ a4, num(6, 0) });
        }
        tr.notes.push_back(std::move(nn));
    }
    P->tracks.push_back(std::move(tr));
    return P;
}

// ------------------------------------------------------------------ MIDI
struct SmfTrack {
    std::string name;
    struct N { double s, e; int p; };
    std::vector<N> notes;
    std::vector<std::pair<double, std::string>> lyr, txt;
    std::vector<std::pair<double, double>> bends;
    std::vector<std::string> texts; // テキストイベント(VSQ 用)
};
struct Smf { int div = 480; std::vector<SmfTrack> tracks; std::vector<std::pair<double, double>> tempos; int nu = 4, de = 4; bool sig = false; };

// MIDI ファイル(SMF)のトラック・テンポ・イベントを読む
static Smf ReadSmf(const std::string& buf) {
    const unsigned char* u = (const unsigned char*)buf.data(); size_t L = buf.size();
    if (L < 14 || memcmp(u, "MThd", 4) != 0) throw ParseError("MIDI ファイルではありません");
    auto u32 = [&](size_t p) { return (uint32_t)u[p] << 24 | (uint32_t)u[p + 1] << 16 | (uint32_t)u[p + 2] << 8 | u[p + 3]; };
    Smf smf; smf.div = (u[12] << 8) | u[13];
    if (smf.div & 0x8000) throw std::runtime_error("SMPTE 形式の時間単位には対応していません");
    size_t p = 8 + u32(4);
    while (p + 8 <= L) {
        bool isTrk = memcmp(u + p, "MTrk", 4) == 0; uint32_t len = u32(p + 4);
        size_t q = p + 8, end = std::min(L, q + (size_t)len); p = end;
        if (!isTrk) continue;
        SmfTrack tr; double tick = 0; int run = 0;
        std::map<int, std::vector<double>> open;
        auto vlq = [&]() { double v = 0; unsigned char b; do { if (q >= end) break; b = u[q++]; v = v * 128 + (b & 127); } while ((b & 128) && q < end); return v; };
        while (q < end) {
            tick += vlq(); if (q >= end) break;
            int st = u[q];
            if (st < 0x80) st = run; else { q++; if (st < 0xF0) run = st; }
            if (st == 0xFF) {
                if (q >= end) break;
                int type = u[q++]; size_t l = (size_t)vlq();
                if (q + l > end) l = end - q;
                std::string d((const char*)u + q, l); q += l;
                if (type == 0x51 && l == 3) smf.tempos.push_back({ tick, 60000000.0 / (((unsigned char)d[0] << 16) | ((unsigned char)d[1] << 8) | (unsigned char)d[2]) });
                else if (type == 0x58 && l >= 2 && !smf.sig) { smf.sig = true; smf.nu = d[0] ? (unsigned char)d[0] : 4; smf.de = 1 << (unsigned char)d[1]; if (!smf.de) smf.de = 4; }
                else if (type == 0x03) tr.name = DecodeText(d);
                else if (type == 0x05) tr.lyr.push_back({ tick, DecodeText(d) });
                else if (type == 0x01) { tr.txt.push_back({ tick, DecodeText(d) }); tr.texts.push_back(d); }
                else if (type == 0x2F) break;
            } else if (st == 0xF0 || st == 0xF7) { q += (size_t)vlq(); }
            else {
                int hi = st & 0xF0, ch = st & 15;
                if (q >= end) break;
                int a = u[q++], b = 0;
                if (!(hi == 0xC0 || hi == 0xD0)) { if (q >= end) break; b = u[q++]; }
                int key = ch * 128 + a;
                if (hi == 0x90 && b > 0) open[key].push_back(tick);
                else if (hi == 0x80 || (hi == 0x90 && b == 0)) { auto& arr = open[key]; if (!arr.empty()) { tr.notes.push_back({ arr.front(), tick, a }); arr.erase(arr.begin()); } }
                else if (hi == 0xE0) tr.bends.push_back({ tick, (double)(((b << 7) | a) - 8192) });
            }
        }
        smf.tracks.push_back(std::move(tr));
    }
    return smf;
}

// MIDI ファイル(.mid)を読む
static std::shared_ptr<Project> ParseMidi(const std::string& buf, double bendRange) {
    if (!(bendRange > 0)) bendRange = 2;
    Smf smf = ReadSmf(buf);
    auto P = std::make_shared<Project>(); P->fmt = "MIDI";
    P->tm = MakeTempoMap(smf.tempos.empty() ? std::vector<std::pair<double, double>>{ { 0, 120 } } : smf.tempos, smf.div);
    const TempoMap& tm = P->tm;
    for (size_t i = 0; i < smf.tracks.size(); i++) {
        auto& tr = smf.tracks[i];
        if (tr.notes.empty()) { if (P->title.empty() && !tr.name.empty()) P->title = tr.name; continue; }
        std::map<double, std::string> lm;
        for (auto& l : (tr.lyr.empty() ? tr.txt : tr.lyr)) if (!lm.count(l.first)) lm[l.first] = l.second;
        OffsetFn bf;
        bool anyBend = false; for (auto& b : tr.bends) if (b.second != 0) anyBend = true;
        if (anyBend) {
            std::vector<double> X, Yv;
            for (auto& b : tr.bends) { X.push_back(tm.t2s(b.first)); Yv.push_back(b.second / 8192 * bendRange); }
            bf = MakePointsOffset(X, Yv, {}, false);
        }
        std::stable_sort(tr.notes.begin(), tr.notes.end(), [](auto& a, auto& b) { return a.s < b.s; });
        Track t{ TrackName(tr.name, i), {} };
        for (auto& n : tr.notes) {
            std::string ly; auto it = lm.find(n.s); if (it != lm.end()) ly = it->second;
            if (ly == "-" || ly == "+") ly.clear();
            t.notes.push_back(MakeNote(tm.t2s(n.s), tm.t2s(n.e), n.p, ly, { bf }));
        }
        P->tracks.push_back(std::move(t));
    }
    return P;
}

// ------------------------------------------------------------------ XML の道具
static std::string LocalName(const pugi::xml_node& n) { std::string s = n.name(); size_t c = s.rfind(':'); return c == std::string::npos ? s : s.substr(c + 1); }
// 名前の候補のどれかに当たる、最初の子要素
static pugi::xml_node XmlChild(const pugi::xml_node& el, std::initializer_list<const char*> names) {
    for (auto c : el.children()) { if (c.type() != pugi::node_element) continue; std::string ln = LocalName(c); for (auto nm : names) if (ln == nm) return c; }
    return {};
}
// 要素の中の文字列(子要素の中も全部つなげる)
static std::string TextContent(const pugi::xml_node& n) {
    std::string s;
    for (auto c : n.children()) {
        if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata) s += c.value();
        else if (c.type() == pugi::node_element) s += TextContent(c);
    }
    return s;
}
// 名前の候補のどれかに当たる、最初の子要素の文字列
static std::string XmlText(const pugi::xml_node& el, std::initializer_list<const char*> names) { auto c = XmlChild(el, names); return c ? Trim(TextContent(c)) : ""; }
// tag という名前の子要素の一覧
static std::vector<pugi::xml_node> XmlChildren(const pugi::xml_node& el, const char* tag) {
    std::vector<pugi::xml_node> r; if (!el) return r;
    for (auto c : el.children()) if (c.type() == pugi::node_element && LocalName(c) == tag) r.push_back(c);
    return r;
}
// tag という名前の要素を、子孫まで全部探す
static void FindByTag(const pugi::xml_node& el, const char* tag, std::vector<pugi::xml_node>& out) {
    for (auto c : el.children()) if (c.type() == pugi::node_element) { if (LocalName(c) == tag) out.push_back(c); FindByTag(c, tag, out); }
}
// tag という名前の要素を、子孫まで全部探す
static std::vector<pugi::xml_node> FindByTag(const pugi::xml_node& el, const char* tag) { std::vector<pugi::xml_node> r; FindByTag(el, tag, r); return r; }
// XML の文字列を読む(読めなければ例外)
static void LoadXml(pugi::xml_document& doc, const std::string& text) {
    auto r = doc.load_buffer(text.data(), text.size(), pugi::parse_default | pugi::parse_ws_pcdata_single, pugi::encoding_utf8);
    if (!r) throw ParseError("XML として読めません");
}
// 属性を数値で読む(無ければ d)
static double AttrNumber(const pugi::xml_node& n, const char* a, double d = kNaN) { auto at = n.attribute(a); if (!at) return d; return ToNumber(at.value(), d); }
// 属性を整数で読む(無ければ d)
static double AttrInt(const pugi::xml_node& n, const char* a) { auto at = n.attribute(a); if (!at) return kNaN; return ToInt(at.value()); }

// ------------------------------------------------------------------ ピッチの推定
// Synthesizer V や VOCALOID は歌うピッチをエンジンが作るので、PF にはユーザーが変えた所しか残っていない。
// 推定を ON にすると、足りない所を補う: 隣のノートとのなめらかなつなぎ、標準の
// ビブラート(SV)、保存されている点を通るように混ぜる。
static thread_local bool g_estimate = false;

struct BN { double t0, t1, p, L, R; };
// ノートと、隣のノートとのなめらかなつなぎでできた音の高さ
static std::function<double(double)> transitionBase(std::vector<BN> ns, double maxGap) {
    if (ns.empty()) return {};
    std::stable_sort(ns.begin(), ns.end(), [](const BN& a, const BN& b) { return a.t0 < b.t0; });
    auto v = std::make_shared<std::vector<BN>>(std::move(ns));
    return [v, maxGap](double t) -> double {
        auto& V = *v; size_t n = V.size();
        size_t lo = 0, hi = n;
        while (hi - lo > 1) { size_t m = (lo + hi) >> 1; if (V[m].t0 <= t) lo = m; else hi = m; }
        size_t i = lo;
        auto blend = [&](size_t a, size_t b, double& out) -> bool {
            if (V[b].t0 - V[a].t1 > maxGap) return false;
            double s = V[b].t0 - V[b].L, e = V[b].t0 + V[b].R; if (t < s || t > e || e <= s) return false;
            double u = (t - s) / (e - s); u = u * u * (3 - 2 * u);
            out = V[a].p + (V[b].p - V[a].p) * u; return true;
        };
        double o;
        if (i + 1 < n && blend(i, i + 1, o)) return o;
        if (i > 0 && blend(i - 1, i, o)) return o;
        // 無音の所では、後ろ半分はもう次のノート
        size_t k = i;
        if (i + 1 < n && t > V[i].t1 && t >= (V[i].t1 + V[i + 1].t0) / 2) k = i + 1;
        // 無音の後のノートは、少し下からしゃくり上げる
        bool alone = k == 0 || V[k].t0 - V[k - 1].t1 > maxGap;
        if (alone && t < V[k].t0 + 0.12 && t >= V[k].t0 - 0.06) { double u = (t - (V[k].t0 - 0.06)) / 0.18; u = u * u * (3 - 2 * u); return V[k].p - 0.8 * (1 - u); }
        return V[k].p;
    };
}

// 保存されている点とのずれ(点 - 元の線)を点の間でなめらかに補間し、外側ではフェードアウトする
struct Residual {
    struct Seg { std::vector<double> t, r, m; };
    std::vector<Seg> segs; double fade = 0.12;
    void build(std::vector<std::pair<double, double>> pts, double maxGap) {
        std::stable_sort(pts.begin(), pts.end(), [](auto& a, auto& b) { return a.first < b.first; });
        Seg cur;
        auto flush = [&] {
            if (cur.t.empty()) return;
            size_t n = cur.t.size(); cur.m.assign(n, 0);
            // 単調な3次補間(Fritsch-Carlson)の傾き
            std::vector<double> d(n > 1 ? n - 1 : 0);
            for (size_t k = 0; k + 1 < n; k++) { double h = cur.t[k + 1] - cur.t[k]; d[k] = h > 0 ? (cur.r[k + 1] - cur.r[k]) / h : 0; }
            for (size_t k = 0; k < n; k++) {
                if (n == 1) break;
                if (k == 0) cur.m[k] = d[0]; else if (k == n - 1) cur.m[k] = d[n - 2];
                else cur.m[k] = (d[k - 1] * d[k] <= 0) ? 0 : (d[k - 1] + d[k]) / 2;
            }
            for (size_t k = 0; k + 1 < n; k++) {
                if (d[k] == 0) { cur.m[k] = cur.m[k + 1] = 0; continue; }
                double a = cur.m[k] / d[k], b = cur.m[k + 1] / d[k], s = a * a + b * b;
                if (s > 9) { double tau = 3 / sqrt(s); cur.m[k] = tau * a * d[k]; cur.m[k + 1] = tau * b * d[k]; }
            }
            segs.push_back(std::move(cur)); cur = Seg();
        };
        for (auto& p : pts) {
            if (!cur.t.empty() && p.first - cur.t.back() > maxGap) flush();
            if (!cur.t.empty() && p.first == cur.t.back()) { cur.r.back() = p.second; continue; }
            cur.t.push_back(p.first); cur.r.push_back(p.second);
        }
        flush();
    }
    // 重み(0〜1)とずれを返す
    double eval(double t, double& r) const {
        if (segs.empty()) { r = 0; return 0; }
        size_t lo = 0, hi = segs.size();
        while (hi - lo > 1) { size_t m = (lo + hi) >> 1; if (segs[m].t.front() <= t) lo = m; else hi = m; }
        double bestW = 0; r = 0;
        for (size_t k = lo > 0 ? lo - 1 : 0; k < std::min(segs.size(), lo + 2); k++) {
            auto& S = segs[k]; double w, rv;
            if (t < S.t.front()) { double x = (S.t.front() - t) / fade; if (x >= 1) continue; w = 1 - x; rv = S.r.front(); }
            else if (t > S.t.back()) { double x = (t - S.t.back()) / fade; if (x >= 1) continue; w = 1 - x; rv = S.r.back(); }
            else {
                w = 1; size_t a = std::upper_bound(S.t.begin(), S.t.end(), t) - S.t.begin(); if (a > 0) a--; if (a + 1 >= S.t.size()) { rv = S.r.back(); }
                else {
                    double h = S.t[a + 1] - S.t[a], u = h > 0 ? (t - S.t[a]) / h : 0, u2 = u * u, u3 = u2 * u;
                    rv = (2 * u3 - 3 * u2 + 1) * S.r[a] + (u3 - 2 * u2 + u) * h * S.m[a] + (-2 * u3 + 3 * u2) * S.r[a + 1] + (u3 - u2) * h * S.m[a + 1];
                }
            }
            w = w * w * (3 - 2 * w);
            if (w > bestW) { bestW = w; r = rv; }
        }
        return bestW;
    }
};


// VOCALOID: 隣のノートとのポルタメント(エンジンが作る分)を、ピッチベンドに足す
static void AddTransitions(std::vector<Note>& notes) {
    if (!g_estimate || notes.size() < 2) return;
    std::vector<BN> bn; for (auto& n : notes) if (!n.rest) bn.push_back({ n.t0, n.t1, n.pitch, 0.06, 0.06 });
    auto base = transitionBase(bn, 0.12); if (!base) return;
    for (auto& n : notes) {
        if (n.rest) continue;
        if (n.curve.empty()) { n.curve.a = n.t0 - 0.05; n.curve.step = 0.005; n.curve.v.assign((size_t)std::max(2.0, std::ceil((n.t1 - n.curve.a) / 0.005) + 1), (float)n.pitch); }
        bool any = false;
        for (size_t i = 0; i < n.curve.v.size(); i++) { double d = base(n.curve.a + i * n.curve.step) - n.pitch; if (std::abs(d) > 1e-4) any = true; n.curve.v[i] += (float)d; }
        if (!any) { bool flat = true; for (auto v : n.curve.v) if (std::abs(v - n.pitch) > 1e-4) flat = false; if (flat) n.curve.v.clear(); }
    }
}

// ------------------------------------------------------------------ VSQX
static std::shared_ptr<Project> ParseVsqx(const std::string& text) {
    pugi::xml_document doc; LoadXml(doc, text);
    auto mts = FindByTag(doc, "masterTrack"); if (mts.empty()) throw ParseError("masterTrack が見つかりません");
    auto mt = mts[0];
    double res = OrDefault(ToInt(XmlText(mt, { "resolution" })), 480);
    std::vector<std::pair<double, double>> tempos;
    for (auto c : XmlChildren(mt, "tempo")) tempos.push_back({ OrDefault(ToInt(XmlText(c, { "posTick", "t" })), 0), OrDefault(ToNumber(XmlText(c, { "bpm", "v" })), 12000) / 100 });
    auto tss = XmlChildren(mt, "timeSig");
    double nu = tss.empty() ? 4 : OrDefault(ToInt(XmlText(tss[0], { "nu" })), 4), de = tss.empty() ? 4 : OrDefault(ToInt(XmlText(tss[0], { "de" })), 4);
    double pre = std::max(0.0, OrDefault(ToInt(XmlText(mt, { "preMeasure" })), 0)) * std::round(res * 4 * nu / de);
    auto P = std::make_shared<Project>(); P->fmt = "VSQX";
    P->tm = MakeTempoMap(ShiftTempos(tempos.empty() ? std::vector<std::pair<double, double>>{ { 0, 120 } } : tempos, pre), res);
    const TempoMap& tm = P->tm;
    auto vts = FindByTag(doc, "vsTrack");
    for (size_t i = 0; i < vts.size(); i++) {
        auto tr = vts[i]; std::vector<Note> notes;
        for (auto part : tr.children()) {
            if (part.type() != pugi::node_element) continue;
            std::string ln = LocalName(part); if (ln != "musicalPart" && ln != "vsPart") continue;
            double pp = OrDefault(ToInt(XmlText(part, { "posTick", "t" })), 0);
            std::vector<std::pair<double, double>> bends, sens;
            for (auto cc : XmlChildren(part, "cc")) {
                auto v = XmlChild(cc, { "v" }); if (!v) continue;
                double tk = OrDefault(ToInt(XmlText(cc, { "t", "posTick" })), 0), val = ToNumber(TextContent(v));
                std::string id = v.attribute("id").value();
                if (id == "P") bends.push_back({ tk, val }); else if (id == "S") sens.push_back({ tk, val });
            }
            auto bf = MakeBendOffset(tm, pp - pre, bends, sens);
            for (auto n : XmlChildren(part, "note")) {
                double a = pp - pre + OrDefault(ToInt(XmlText(n, { "posTick", "t" })), 0), d = OrDefault(ToInt(XmlText(n, { "durTick", "dur", "d" })), 0), num = ToInt(XmlText(n, { "noteNum", "n" }));
                if (!std::isfinite(num)) continue;
                notes.push_back(MakeNote(tm.t2s(a), tm.t2s(a + d), num, CleanLyric(XmlText(n, { "lyric", "y" })), { bf }));
            }
        }
        if (!notes.empty()) { SortNotes(notes); AddTransitions(notes); P->tracks.push_back({ TrackName(XmlText(tr, { "trackName", "name" }), i), std::move(notes) }); }
    }
    return P;
}

// ------------------------------------------------------------------ JSON の道具
static const json* JsonGet(const json& j, const char* k) { if (!j.is_object()) return nullptr; auto it = j.find(k); if (it == j.end() || it->is_null()) return nullptr; return &*it; }
// JSON の数値を読む(無ければ d)
static double JsonNumber(const json& j, const char* k, double d = kNaN) { auto p = JsonGet(j, k); if (!p || !p->is_number()) return d; return p->get<double>(); }
// JSON の文字列を読む(無ければ空)
static std::string JsonString(const json& j, const char* k) { auto p = JsonGet(j, k); if (!p || !p->is_string()) return ""; return p->get<std::string>(); }
static const json& jarr(const json& j, const char* k) { static const json empty = json::array(); auto p = JsonGet(j, k); if (!p || !p->is_array()) return empty; return *p; }

// ------------------------------------------------------------------ SVP
static OffsetFn MakeSvVibrato(const json& n, double t0, double t1, std::function<double(double)> env = {}) {
    static const json emptyObj = json::object();
    auto ap = JsonGet(n, "attributes");
    const json& a = (ap && ap->is_object()) ? *ap : emptyObj;
    bool has = false; for (auto k : { "dF0Vbr", "fF0Vbr", "tF0VbrStart", "tF0VbrLeft", "tF0VbrRight", "pF0Vbr" }) if (JsonGet(a, k)) has = true;
    if (!has && !g_estimate) return {};
    double depth = JsonGet(a, "dF0Vbr") ? JsonNumber(a, "dF0Vbr", 0) : 1;
    // 推定: 深さは山から谷までの半音とし、Studio 2 のビブラートの強さとビブラートの包絡線をかける
    if (g_estimate) depth *= 0.5 * (JsonGet(a, "dF0VbrMod") ? JsonNumber(a, "dF0VbrMod", 1) : 1);
    if (!(std::abs(depth) > 0)) return {};
    double fF = JsonNumber(a, "fF0Vbr", 0), freq = fF > 0 ? fF : 5.5;
    double start = JsonGet(a, "tF0VbrStart") ? std::max(0.0, JsonNumber(a, "tF0VbrStart", 0)) : 0.25;
    double fi = JsonGet(a, "tF0VbrLeft") ? std::max(0.0, JsonNumber(a, "tF0VbrLeft", 0)) : 0.2, fo = JsonGet(a, "tF0VbrRight") ? std::max(0.0, JsonNumber(a, "tF0VbrRight", 0)) : 0.2, ph = OrDefault(JsonNumber(a, "pF0Vbr", 0), 0);
    double vs = t0 + start; if (vs >= t1) return {};
    return [=](double t) -> double {
        if (t < vs || t > t1) return 0;
        double e = 1, x = t - vs, y = t1 - t;
        if (fi > 0 && x < fi) e = x / fi;
        if (fo > 0 && y < fo) e = std::min(e, y / fo);
        if (env) e *= env(t);
        return depth * e * sin(2 * 3.14159265358979323846 * freq * x + ph);
    };
}
// t 秒の音の高さ。近くに制御点が無ければ NaN
static std::function<double(double)> svControlsFn(const json& controls, double off, const TempoMap& tm) {
    std::vector<std::pair<double, double>> pairs;
    for (auto& c : controls) {
        std::string type = JsonString(c, "type");
        double pos = JsonNumber(c, "pos", 0), pitch = JsonNumber(c, "pitch", 0);
        if (type == "curve" && JsonGet(c, "points")) { auto& pts = jarr(c, "points"); for (size_t k = 0; k + 1 < pts.size(); k += 2) pairs.push_back({ tm.t2s(off + pos + pts[k].get<double>()), pitch + pts[k + 1].get<double>() }); }
        else if (type == "point") pairs.push_back({ tm.t2s(off + pos), pitch });
    }
    if (pairs.empty()) return {};
    std::stable_sort(pairs.begin(), pairs.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<double> xs, ys; for (auto& p : pairs) { xs.push_back(p.first); ys.push_back(p.second); }
    size_t n = xs.size();
    return [xs, ys, n](double t) -> double {
        if (t < xs[0] || t > xs[n - 1]) return kNaN;
        size_t lo = 0, hi = n - 1;
        while (hi - lo > 1) { size_t m = (lo + hi) >> 1; if (xs[m] <= t) lo = m; else hi = m; }
        if (xs[hi] - xs[lo] > 0.5) return kNaN;
        double d = xs[hi] - xs[lo]; if (d == 0) d = 1e-9;
        return ys[lo] + (ys[hi] - ys[lo]) * ((t - xs[lo]) / d);
    };
}
// Synthesizer V の .svp を読む
static std::shared_ptr<Project> ParseSvp(const std::string& bytes) {
    std::string text = DecodeText(bytes);
    while (!text.empty() && text.back() == '\0') text.pop_back();
    json j = json::parse(text);
    std::vector<std::pair<double, double>> tempos;
    if (auto tt = JsonGet(j, "time")) for (auto& t : jarr(*tt, "tempo")) tempos.push_back({ OrDefault(JsonNumber(t, "position", 0), 0), JsonNumber(t, "bpm") });
    if (tempos.empty()) tempos.push_back({ 0, 120 });
    auto P = std::make_shared<Project>(); P->fmt = "SVP";
    P->tm = MakeTempoMap(tempos, kBlick); const TempoMap& tm = P->tm;
    std::unordered_map<std::string, const json*> lib;
    bool v2 = JsonNumber(j, "version", 0) >= 160;
    for (auto& g : jarr(j, "library")) { lib[JsonString(g, "uuid")] = &g; if (auto pc = JsonGet(g, "pitchControls")) if (pc->is_array()) v2 = true; }
    P->variant = v2 ? "Studio 2" : "Studio 1";
    if (auto m = JsonGet(j, "meta")) P->title = JsonString(*m, "name");
    static const std::regex SV_SPECIAL("^(br|cl|sil|pau)$", std::regex::icase);
    auto& trs = jarr(j, "tracks");
    for (size_t i = 0; i < trs.size(); i++) {
        auto& tr = trs[i]; std::vector<Note> notes;
        auto addGroup = [&](const json* g, const json* ref) {
            if (!g || !JsonGet(*g, "notes")) return;
            double off = ref ? OrDefault(JsonNumber(*ref, "blickOffset", 0), 0) : 0, shift = ref ? OrDefault(JsonNumber(*ref, "pitchOffset", 0), 0) : 0;
            double lo = ref && JsonGet(*ref, "blickAbsoluteBegin") ? JsonNumber(*ref, "blickAbsoluteBegin", -kInf) : -kInf;
            double hi = ref && JsonNumber(*ref, "blickAbsoluteEnd", 0) > 0 ? JsonNumber(*ref, "blickAbsoluteEnd") : kInf;
            OffsetFn pf;
            if (auto prm = JsonGet(*g, "parameters")) if (auto pd0 = JsonGet(*prm, "pitchDelta")) {
                auto& pd = jarr(*pd0, "points");
                if (pd.size() >= 2) {
                    std::vector<double> xs, ys;
                    for (size_t k = 0; k + 1 < pd.size(); k += 2) { xs.push_back(tm.t2s(off + pd[k].get<double>())); double v = pd[k + 1].get<double>(); ys.push_back(v <= -1199 ? 0 : v / 100); }
                    pf = MakePointsOffset(xs, ys, {}, true);
                }
            }
            if (g_estimate) {
                // このグループのノート、つなぎの元の線、制御点、ビブラートの包絡線
                struct GN { const json* n; double s0, s1, p; std::string raw; };
                std::vector<GN> gn; std::vector<BN> bn;
                for (auto& n : jarr(*g, "notes")) {
                    double a = off + JsonNumber(n, "onset", 0); if (a < lo || a >= hi) continue;
                    double p = JsonNumber(n, "pitch", 60) + shift + OrDefault(JsonNumber(n, "detune", 0), 0) / 100;
                    std::string raw = Trim(JsonString(n, "lyrics"));
                    double s0 = tm.t2s(a), s1 = tm.t2s(a + JsonNumber(n, "duration", 0));
                    gn.push_back({ &n, s0, s1, p, raw });
                    if (std::regex_match(raw, SV_SPECIAL)) continue;
                    double L = 0.07, R = 0.07;
                    if (auto at = JsonGet(n, "attributes")) { if (JsonGet(*at, "tF0Left")) L = std::max(0.01, JsonNumber(*at, "tF0Left", 0.07)); if (JsonGet(*at, "tF0Right")) R = std::max(0.01, JsonNumber(*at, "tF0Right", 0.07)); }
                    bn.push_back({ s0, s1, p, L, R });
                }
                auto base = transitionBase(bn, 0.12);
                std::function<double(double)> env;
                if (auto prm = JsonGet(*g, "parameters")) if (auto ve = JsonGet(*prm, "vibratoEnv")) {
                    auto& pts = jarr(*ve, "points");
                    if (pts.size() >= 2) { std::vector<double> xs, ys; for (size_t k = 0; k + 1 < pts.size(); k += 2) { xs.push_back(tm.t2s(off + pts[k].get<double>())); ys.push_back(pts[k + 1].get<double>()); } auto f = MakePointsOffset(xs, ys, {}, false); env = [f](double t) { return std::max(0.0, f(t)); }; }
                }
                auto res = std::make_shared<Residual>();
                if (auto pc = JsonGet(*g, "pitchControls")) if (pc->is_array()) {
                    std::vector<std::pair<double, double>> pts;
                    auto add = [&](double blick, double y) { if (blick < -1e15 || blick > 1e18) return; double t = tm.t2s(blick); double b = base ? base(t) : y; double d = pf ? pf(t) : 0; pts.push_back({ t, y + shift - b - d }); };
                    for (auto& c : *pc) {
                        std::string type = JsonString(c, "type"); double pos = JsonNumber(c, "pos", 0), pitch = JsonNumber(c, "pitch", 0);
                        if (type == "curve") { auto& cp = jarr(c, "points"); for (size_t k = 0; k + 1 < cp.size(); k += 2) add(off + pos + cp[k].get<double>(), pitch + cp[k + 1].get<double>()); }
                        else if (type == "point") add(off + pos, pitch);
                    }
                    res->build(std::move(pts), 0.5);
                }
                for (auto& q : gn) {
                    auto vib = MakeSvVibrato(*q.n, q.s0, q.s1, env);
                    double p = q.p;
                    OffsetFn f = [base, pf, res, vib, p](double t) {
                        double r, w = res->eval(t, r);
                        double v = (base ? base(t) : p) + (pf ? pf(t) : 0) + (vib ? (1 - w) * vib(t) : 0) + w * r;
                        return v - p;
                    };
                    bool phon = !q.raw.empty() && q.raw[0] == '.';
                    Note nn = MakeNote(q.s0, q.s1, p, CleanLyric(phon ? q.raw.substr(1) : q.raw), { f });
                    nn.phon = phon ? q.raw.substr(1) : Trim(JsonString(*q.n, "phonemes"));
                    if (std::regex_match(q.raw, SV_SPECIAL)) nn.rest = true;
                    notes.push_back(std::move(nn));
                }
                return;
            }
            std::function<double(double)> abs;
            if (auto pc = JsonGet(*g, "pitchControls")) if (pc->is_array() && !pc->empty()) abs = svControlsFn(*pc, off, tm);
            for (auto& n : jarr(*g, "notes")) {
                double a = off + JsonNumber(n, "onset", 0); if (a < lo || a >= hi) continue;
                double p = JsonNumber(n, "pitch", 60) + shift + OrDefault(JsonNumber(n, "detune", 0), 0) / 100;
                OffsetFn f = pf;
                if (abs) f = [abs, shift, p](double t) { double v = abs(t); return std::isnan(v) ? 0 : v + shift - p; };
                std::string raw = Trim(JsonString(n, "lyrics"));
                bool phon = !raw.empty() && raw[0] == '.';
                std::string lyric = CleanLyric(phon ? raw.substr(1) : raw);
                double s0 = tm.t2s(a), s1 = tm.t2s(a + JsonNumber(n, "duration", 0));
                Note nn = MakeNote(s0, s1, p, lyric, { f, MakeSvVibrato(n, s0, s1) });
                nn.phon = phon ? raw.substr(1) : Trim(JsonString(n, "phonemes"));
                if (std::regex_match(raw, SV_SPECIAL)) nn.rest = true;
                notes.push_back(std::move(nn));
            }
        };
        addGroup(JsonGet(tr, "mainGroup"), JsonGet(tr, "mainRef"));
        for (auto& r : jarr(tr, "groups")) { auto it = lib.find(JsonString(r, "groupID")); addGroup(it == lib.end() ? nullptr : it->second, &r); }
        if (!notes.empty()) {
            SortNotes(notes); P->tracks.push_back({ TrackName(JsonString(tr, "name"), i), std::move(notes) });
            // トラックの色: "dispColor": "AARRGGBB"
            std::string dc = JsonString(tr, "dispColor");
            if (dc.size() >= 6) { char* e = nullptr; unsigned long v = strtoul(dc.substr(dc.size() - 6).c_str(), &e, 16); if (e && *e == 0) P->tracks.back().color = (int64_t)v; }
        }
    }
    return P;
}

// ------------------------------------------------------------------ ZIP
struct Zip {
    mz_zip_archive z{};
    bool ok = false;
    explicit Zip(const std::string& buf) { memset(&z, 0, sizeof(z)); ok = mz_zip_reader_init_mem(&z, buf.data(), buf.size(), 0) != 0; }
    ~Zip() { if (ok) mz_zip_reader_end(&z); }
    std::vector<std::string> names() {
        std::vector<std::string> r; if (!ok) return r;
        mz_uint n = mz_zip_reader_get_num_files(&z);
        for (mz_uint i = 0; i < n; i++) { if (mz_zip_reader_is_file_a_directory(&z, i)) continue; char nm[1024]; mz_zip_reader_get_filename(&z, i, nm, sizeof(nm)); r.push_back(nm); }
        return r;
    }
    bool read(const std::string& name, std::string& out) {
        if (!ok) return false;
        int idx = mz_zip_reader_locate_file(&z, name.c_str(), nullptr, 0); if (idx < 0) return false;
        size_t sz = 0; void* p = mz_zip_reader_extract_to_heap(&z, (mz_uint)idx, &sz, 0); if (!p) return false;
        out.assign((const char*)p, sz); mz_free(p); return true;
    }
};

// ------------------------------------------------------------------ VPR
using DirectFn = std::function<double(double)>; // tick -> 音の高さ(セント)、NaN = 無し
// VOCALOID の .vpr: ノートのピッチの制御点を、t 秒の音の高さにする関数を作る
static DirectFn MakeDirectPitch(const json& notes, double partPos) {
    struct E { double d; double y; };
    std::map<double, E> at;
    for (auto& n : notes) {
        double s = partPos + JsonNumber(n, "pos", 0), e = s + JsonNumber(n, "duration", 0), num = JsonNumber(n, "number", 60);
        for (auto& p : jarr(n, "directPitches")) {
            double t = s + JsonNumber(p, "pos", 0), d = t < s ? s - t : t > e ? t - e : 0;
            auto vp = JsonGet(p, "value"); double y = (vp && vp->is_number()) ? num * 100 + vp->get<double>() : kNaN;
            auto it = at.find(t);
            if (it == at.end() || d < it->second.d || (d == it->second.d && std::isnan(it->second.y) && !std::isnan(y))) at[t] = { d, y };
        }
    }
    if (at.empty()) return {};
    using Seg = std::vector<std::pair<double, double>>;
    std::vector<Seg> segs; Seg cur;
    for (auto& [t, e] : at) {
        if (std::isnan(e.y)) { if (!cur.empty()) { cur.push_back({ t, cur.back().second }); segs.push_back(cur); cur.clear(); } }
        else cur.push_back({ t, e.y });
    }
    if (!cur.empty()) segs.push_back(cur);
    if (segs.empty()) return {};
    return [segs](double tick) -> double {
        int lo = 0, hi = (int)segs.size() - 1, k = -1;
        while (lo <= hi) { int m = (lo + hi) >> 1; if (segs[m][0].first <= tick) { k = m; lo = m + 1; } else hi = m - 1; }
        if (k < 0) return kNaN;
        auto& sg = segs[k]; if (tick > sg.back().first) return kNaN;
        if (sg.size() == 1) return sg[0].second;
        size_t a = 0, b = sg.size() - 1;
        while (b - a > 1) { size_t m = (a + b) >> 1; if (sg[m].first <= tick) a = m; else b = m; }
        double dd = sg[b].first - sg[a].first; if (dd == 0) dd = 1;
        double u = (tick - sg[a].first) / dd;
        return sg[a].second + (sg[b].second - sg[a].second) * std::min(1.0, std::max(0.0, u));
    };
}
// VOCALOID 5/6 の .vpr を読む(zip の中の JSON)
static std::shared_ptr<Project> ParseVpr(const std::string& buf, bool vprx) {
    Zip zip(buf); if (!zip.ok) throw ParseError("VPR ファイルではありません");
    std::string entry; for (auto& n : zip.names()) if (EndsWithNoCase(n, "sequence.json")) { entry = n; break; }
    if (entry.empty()) throw ParseError(std::string("この ") + (vprx ? "VPRX" : "VPR") + " の中に sequence.json がありません");
    std::string txt; zip.read(entry, txt);
    json j = json::parse(DecodeText(txt));
    double res = 480;
    std::vector<std::pair<double, double>> tempos;
    if (auto mt = JsonGet(j, "masterTrack")) if (auto tp = JsonGet(*mt, "tempo")) for (auto& e : jarr(*tp, "events")) tempos.push_back({ JsonNumber(e, "pos", 0), JsonNumber(e, "value", 12000) / 100 });
    if (tempos.empty()) tempos.push_back({ 0, 120 });
    auto P = std::make_shared<Project>(); P->fmt = vprx ? "VPRX" : "VPR"; P->title = JsonString(j, "title");
    P->tm = MakeTempoMap(tempos, res); const TempoMap& tm = P->tm;
    auto& trs = jarr(j, "tracks");
    for (size_t i = 0; i < trs.size(); i++) {
        auto& tr = trs[i]; std::vector<Note> notes;
        for (auto& part : jarr(tr, "parts")) {
            auto& pn = jarr(part, "notes"); if (pn.empty()) continue;
            auto ctl = [&](const char* name) { std::vector<std::pair<double, double>> r; for (auto& c : jarr(part, "controllers")) if (JsonString(c, "name") == name) { for (auto& e : jarr(c, "events")) r.push_back({ JsonNumber(e, "pos", 0), JsonNumber(e, "value", 0) }); break; } return r; };
            double ppos = OrDefault(JsonNumber(part, "pos", 0), 0);
            auto bf = MakeBendOffset(tm, ppos, ctl("pitchBend"), ctl("pitchBendSens"));
            auto dp = MakeDirectPitch(pn, ppos);
            std::function<double(double)> base;
            if (g_estimate) { std::vector<BN> bn; for (auto& n : pn) { double a = ppos + JsonNumber(n, "pos", 0); bn.push_back({ tm.t2s(a), tm.t2s(a + JsonNumber(n, "duration", 0)), JsonNumber(n, "number", 60), 0.06, 0.06 }); } base = transitionBase(bn, 0.12); }
            for (auto& n : pn) {
                double a = ppos + JsonNumber(n, "pos", 0), num = JsonNumber(n, "number", 60);
                OffsetFn f = bf;
                if (base) f = [bf, base, num](double t) { return (bf ? bf(t) : 0) + base(t) - num; };
                if (dp) f = [dp, bf, base, num, &tm](double t) { double c = dp(tm.s2t(t)); return std::isnan(c) ? (bf ? bf(t) : 0) + (base ? base(t) - num : 0) : c / 100 - num; };
                notes.push_back(MakeNote(tm.t2s(a), tm.t2s(a + JsonNumber(n, "duration", 0)), num, CleanLyric(JsonString(n, "lyric")), { f }));
                notes.back().phon = Trim(JsonString(n, "phoneme"));
            }
        }
        if (!notes.empty()) {
            SortNotes(notes); P->tracks.push_back({ TrackName(JsonString(tr, "name"), i), std::move(notes) });
            // トラックの色: "color" は VOCALOID のトラックの色の番号(エディタの並び順)
            static const int64_t VOCALOID_COLORS[] = { 0x0097f6, 0x00b146, 0xa5172f, 0xff1665, 0xce5f8d, 0xb621b5, 0x3250b9, 0x009788,
                0x005b2b, 0x9dc11a, 0xd8c223, 0xff9a00, 0xff5a1c, 0x855446, 0xc046e1, 0x919191 };
            if (JsonGet(tr, "color")) { int ci = (int)JsonNumber(tr, "color", -1); if (ci >= 0 && ci < 16) P->tracks.back().color = VOCALOID_COLORS[ci]; }
        }
    }
    return P;
}

// ------------------------------------------------------------------ CCS (CeVIO)
static std::shared_ptr<Project> ParseCcs(const std::string& text) {
    pugi::xml_document doc; LoadXml(doc, text);
    double res = 960; std::map<std::string, std::string> cast;
    for (auto s : FindByTag(doc, "SoundSource")) { std::string id = s.attribute("Id").value(); if (!id.empty()) { std::string nm = s.attribute("Name").value(); cast[id] = nm.empty() ? id : nm; } }
    static const std::regex reT("^(?:(\\d+):)?(\\d+):(\\d+(?:\\.\\d+)?)$");
    auto secs = [](const std::string& v) { std::smatch m; if (!std::regex_match(v, m, reT)) return 0.0; return (m[1].matched ? atof(m[1].str().c_str()) : 0) * 3600 + atof(m[2].str().c_str()) * 60 + atof(m[3].str().c_str()); };
    auto P = std::make_shared<Project>(); P->fmt = "CCS";
    std::map<std::string, int> seen; bool haveTm = false;
    // トラックごとにテンポがあるので、ここでノートを秒にする(共通のテンポはグリッドにだけ使う)
    for (auto unit : FindByTag(doc, "Unit")) {
        auto song = XmlChild(unit, { "Song" }); if (!song) continue;
        auto tEl = XmlChild(song, { "Tempo" });
        std::vector<std::pair<double, double>> tempos;
        if (tEl) for (auto d : tEl.children()) if (d.type() == pugi::node_element) tempos.push_back({ OrDefault(AttrNumber(d, "Clock"), 0), OrDefault(AttrNumber(d, "Tempo"), 120) });
        auto tmp = std::make_shared<TempoMap>(MakeTempoMap(tempos.empty() ? std::vector<std::pair<double, double>>{ { 0, 120 } } : tempos, res));
        if (!haveTm) { P->tm = *tmp; haveTm = true; }
        const TempoMap& tm = *tmp;
        double off = secs(unit.attribute("StartTime").value());
        auto score = XmlChild(song, { "Score" }); if (!score) continue;
        std::shared_ptr<std::vector<float>> f0;
        auto lfs = FindByTag(song, "LogF0");
        if (!lfs.empty()) {
            auto lf = lfs[0];
            f0 = std::make_shared<std::vector<float>>((size_t)std::max(0.0, OrDefault(AttrInt(lf, "Length"), 0)), std::numeric_limits<float>::quiet_NaN());
            auto& F = *f0; long long idx = 0;
            for (auto d : lf.children()) {
                if (d.type() != pugi::node_element) continue;
                if (d.attribute("Index")) idx = (long long)ToInt(d.attribute("Index").value());
                long long rep = (long long)std::max(1.0, OrDefault(AttrInt(d, "Repeat"), 1));
                float v = (float)ToNumber(TextContent(d));
                for (long long k = 0; k < rep; k++) if (idx + k >= 0 && idx + k < (long long)F.size()) F[(size_t)(idx + k)] = v;
                idx += rep;
            }
            long long last = -1;
            for (long long i = 0; i < (long long)F.size(); i++) {
                if (std::isnan(F[i])) continue;
                if (last >= 0 && i - last > 1 && i - last <= 30) for (long long k = last + 1; k < i; k++) F[k] = F[last] + (F[i] - F[last]) * (float)(k - last) / (float)(i - last);
                last = i;
            }
        }
        const double L440 = log(440.0), L2 = log(2.0);
        std::vector<Note> notes;
        for (auto n : XmlChildren(score, "Note")) {
            double step = AttrInt(n, "PitchStep"), oct = AttrInt(n, "PitchOctave");
            if (!std::isfinite(step) || !std::isfinite(oct)) continue;
            double a = OrDefault(AttrNumber(n, "Clock"), 0), d = OrDefault(AttrNumber(n, "Duration"), 0), pitch = (oct + 1) * 12 + step;
            double t0 = off + tm.t2s(a), t1 = off + tm.t2s(a + d);
            OffsetFn pf;
            if (f0) pf = [f0, off, pitch, L440, L2](double t) -> double {
                auto& F = *f0; double f = (t - off - 0.045) / 0.005; long long i = (long long)floor(f);
                if (i < 0 || i + 1 >= (long long)F.size()) return 0;
                double x = F[i], y = F[i + 1]; if (std::isnan(x) || std::isnan(y)) return 0;
                double m = 69 + 12 * ((x + (y - x) * (f - i)) - L440) / L2 - pitch;
                return std::abs(m) > 12 ? 0 : m;
            };
            notes.push_back(MakeNote(t0, t1, pitch, n.attribute("Lyric").value(), { pf }));
        }
        if (notes.empty()) continue;
        SortNotes(notes);
        std::string base = cast.count(unit.attribute("CastId").value()) ? cast[unit.attribute("CastId").value()] : "CeVIO track";
        int c = ++seen[base];
        P->tracks.push_back({ c > 1 ? base + " " + std::to_string(c) : base, std::move(notes) });
    }
    if (!haveTm) P->tm = MakeTempoMap({ { 0, 120 } }, res);
    return P;
}

// ------------------------------------------------------------------ TSSLN (VoiSona)
static std::shared_ptr<Project> ParseTssln(const std::string& s) {
    if (s.compare(0, 10, "TSSolution") != 0) throw ParseError("VoiSona のプロジェクトではありません");
    const unsigned char* b = (const unsigned char*)s.data(); size_t L = s.size();
    auto i32 = [&](size_t p) -> int32_t { if (p + 4 > L) return 0; int32_t v; memcpy(&v, b + p, 4); return v; };
    auto f64 = [&](size_t p) -> double { if (p + 8 > L) return kNaN; double v; memcpy(&v, b + p, 8); return v; };
    static const char* G1[] = { "Song", "Note", "Dynamics", "Key", "Time", "Beat", "Sound" };
    static const char* G2[] = { "Clock", "Duration", "PitchStep", "PitchOctave", "Lyric", "Tempo", "Name" };
    struct TN { int c = 0, d = 0, st = 0, o = 4; std::string l; };
    struct Song { std::string name; std::vector<std::pair<double, double>> tempos; std::vector<TN> notes; size_t pos; std::vector<float> f0; bool hasF0 = false; };
    std::vector<Song> songs; std::string pend; Song* cur = nullptr; TN* note = nullptr; std::string mode; int lastClock = 0;
    auto isAlpha = [](unsigned char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    size_t i = 0;
    while (i < L) {
        if (i > 0 && isAlpha(b[i - 1])) { i++; continue; }
        const char* g1 = nullptr; const char* g2 = nullptr; size_t mlen = 0;
        for (auto w : G1) { size_t n = strlen(w); if (i + n + 1 <= L && memcmp(b + i, w, n) == 0 && b[i + n] == 0) { g1 = w; mlen = n + 1; break; } }
        if (!g1) for (auto w : G2) { size_t n = strlen(w); if (i + n + 2 <= L && memcmp(b + i, w, n) == 0 && b[i + n] == 0 && b[i + n + 1] == 1) { g2 = w; mlen = n + 2; break; } }
        if (!g1 && !g2) { i++; continue; }
        size_t mi = i; i += mlen;
        if (g1) {
            std::string k = g1;
            if (k == "Song") { songs.push_back({ pend, {}, {}, mi }); cur = &songs.back(); mode = ""; note = nullptr; }
            else if (k == "Note") { if (!cur) continue; cur->notes.push_back({}); note = &cur->notes.back(); mode = "note"; }
            else if (k == "Sound") mode = "tempo";
            else mode = "other";
            continue;
        }
        std::string key = g2; size_t p = i; if (p + 2 > L) break;
        unsigned size = b[p], ty = b[p + 1];
        if (ty == 1 && size == 5) {
            int v = i32(p + 2);
            if (key == "Clock") { if (mode == "note" && note) note->c = v; else lastClock = v; }
            else if (mode == "note" && note) { if (key == "Duration") note->d = v; else if (key == "PitchStep") note->st = v; else if (key == "PitchOctave") note->o = v; }
        } else if (ty == 4 && size == 9) {
            if (key == "Tempo" && cur) cur->tempos.push_back({ (double)lastClock, f64(p + 2) });
        } else if (ty == 5) {
            size_t e = p + 2; while (e < L && b[e] != 0) e++;
            std::string str = DecodeText(s.substr(p + 2, e - (p + 2)));
            if (key == "Lyric" && mode == "note" && note) note->l = str; else if (key == "Name") pend = str;
        }
    }
    // ピッチ: LogF0CTick は制御 tick(10 クロック)ごとの ln(Hz)
    {
        const std::string tag("LogF0CTick\0", 11);
        size_t from = 0;
        while (true) {
            size_t mm = s.find(tag, from); if (mm == std::string::npos) break; from = mm + tag.size();
            size_t li = s.find(std::string("Length\0", 7), mm); if (li == std::string::npos || li - mm > 30) continue;
            int len = i32(li + 10); if (!(len > 0 && len < 5000000)) continue;
            Song* sg = nullptr; for (auto& q : songs) if (q.pos <= mm) sg = &q; if (!sg) continue;
            std::vector<float> arr(len, std::numeric_limits<float>::quiet_NaN());
            static const char* TK[] = { "Data", "Index", "Value", "Repeat" };
            auto nextTok = [&](size_t f, size_t& at, int& which) -> bool {
                for (size_t k = f; k < L; k++) for (int w = 0; w < 4; w++) { size_t n = strlen(TK[w]); if (k + n + 1 <= L && memcmp(b + k, TK[w], n) == 0 && b[k + n] == 0) { at = k; which = w; return true; } }
                return false;
            };
            long long idx = 0; size_t last = li + 14, scan = li + 14; bool hasCu = false; double cuV = kNaN; bool cuHas = false; long long cuR = 1;
            auto flush = [&]() { if (hasCu && cuHas) { for (long long k = 0; k < cuR; k++) if (idx + k >= 0 && idx + k < len) arr[(size_t)(idx + k)] = (float)cuV; idx += cuR; } };
            size_t at; int which;
            while (nextTok(scan, at, which) && at - last <= 12) {
                size_t q = at + strlen(TK[which]) + 1;
                if (which == 0) { flush(); hasCu = true; cuHas = false; cuV = kNaN; cuR = 1; last = q; scan = q; continue; }
                if (!hasCu) break;
                if (which == 2) { cuV = f64(q + 3); cuHas = true; last = q + 11; }
                else { int v = i32(q + 3); if (which == 1) idx = v; else cuR = std::max(1, v); last = q + 7; }
                scan = last;
            }
            flush();
            long long prev = -1;
            for (long long k = 0; k < len; k++) { if (std::isnan(arr[k])) continue; if (prev >= 0 && k - prev > 1 && k - prev <= 30) for (long long m = prev + 1; m < k; m++) arr[m] = arr[prev] + (arr[k] - arr[prev]) * (float)(m - prev) / (float)(k - prev); prev = k; }
            std::vector<float> sm = arr;
            for (int k = 3; k < len - 3; k++) {
                if (std::isnan(arr[k])) continue;
                float w[7]; int c = 0; for (int d = -3; d <= 3; d++) if (!std::isnan(arr[k + d])) w[c++] = arr[k + d];
                if (c >= 5) { std::sort(w, w + c); sm[k] = w[c >> 1]; }
            }
            sg->f0 = std::move(sm); sg->hasF0 = true;
        }
    }
    auto P = std::make_shared<Project>(); P->fmt = "TSSLN"; double res = 960; bool haveTm = false;
    for (size_t si = 0; si < songs.size(); si++) {
        auto& sg = songs[si];
        auto tmp = std::make_shared<TempoMap>(MakeTempoMap(sg.tempos.empty() ? std::vector<std::pair<double, double>>{ { 0, 120 } } : sg.tempos, res));
        if (!haveTm) { P->tm = *tmp; haveTm = true; }
        const TempoMap& tm = *tmp;
        auto f0 = sg.hasF0 ? std::make_shared<std::vector<float>>(std::move(sg.f0)) : nullptr;
        const double L440 = log(440.0), L2 = log(2.0);
        std::vector<Note> notes;
        static const std::regex reBr("\\[[^\\]]*\\]");
        for (auto& n : sg.notes) {
            if (n.d <= 0) continue;
            double pitch = (n.o + 1) * 12 + n.st;
            OffsetFn pf;
            if (f0) pf = [f0, tmp, pitch, L440, L2](double t) -> double {
                auto& F = *f0; double f = tmp->s2t(t) / 10; long long i0 = (long long)floor(f);
                if (i0 < 0 || i0 + 1 >= (long long)F.size()) return 0;
                double x = F[i0], y = F[i0 + 1]; if (std::isnan(x) || std::isnan(y)) return 0;
                double m = 69 + 12 * ((x + (y - x) * (f - i0)) - L440) / L2 - pitch;
                return std::abs(m) > 8 ? 0 : m;
            };
            notes.push_back(MakeNote(tm.t2s(n.c), tm.t2s((double)n.c + n.d), pitch, CleanLyric(std::regex_replace(n.l, reBr, "")), { pf }));
        }
        if (!notes.empty()) { SortNotes(notes); P->tracks.push_back({ TrackName(sg.name, si), std::move(notes) }); }
    }
    if (!haveTm) P->tm = MakeTempoMap({ { 0, 120 } }, res);
    return P;
}

// ------------------------------------------------------------------ VSQ (VOCALOID 1/2)
using IniSec = std::vector<std::pair<std::string, std::string>>;
// INI 形式(VSQ のテキスト)を、セクションごとのキーと値にする
static std::map<std::string, IniSec> ParseIni(const std::string& text) {
    std::map<std::string, IniSec> out; IniSec* cur = nullptr;
    std::istringstream ss(text); std::string raw;
    while (std::getline(ss, raw)) {
        std::string line = Trim(raw); if (line.empty()) continue;
        if (line.size() >= 2 && line[0] == '[' && line.back() == ']') { cur = &out[line.substr(1, line.size() - 2)]; cur->clear(); continue; }
        size_t i = line.find('='); if (cur && i != std::string::npos && i > 0) cur->push_back({ line.substr(0, i), line.substr(i + 1) });
    }
    return out;
}
// INI のセクションを名前で探す(無ければ nullptr)
static const IniSec* IniSection(const std::map<std::string, IniSec>& ini, const std::string& k) { auto it = ini.find(k); return it == ini.end() ? nullptr : &it->second; }
// INI のセクションからキーの値を読む(無ければ false)
static bool IniGet(const IniSec* sec, const std::string& k, std::string& v) { if (!sec) return false; for (auto& [a, b] : *sec) if (a == k) { v = b; return true; } return false; }
// INI のセクションからキーの文字列を読む(無ければ空)
static std::string IniString(const IniSec* sec, const std::string& k) { std::string v; IniGet(sec, k, v); return v; }
// カンマ区切りの最初の項目
static std::string FirstCsvField(const std::string& v) {
    std::string s = v; size_t i = 0; while (i < s.size() && isspace((unsigned char)s[i])) i++;
    if (i < s.size() && s[i] == '"') {
        std::string out; for (size_t k = i + 1; k < s.size(); k++) { if (s[k] == '"') { if (k + 1 < s.size() && s[k + 1] == '"') { out += '"'; k++; } else return out; } else out += s[k]; }
    }
    return Trim(SplitString(s, ',')[0]);
}
// VOCALOID 1/2 の .vsq を読む(MIDI の中のテキスト)
static std::shared_ptr<Project> ParseVsq(const std::string& buf) {
    Smf smf = ReadSmf(buf); double res = smf.div;
    double bar = std::round(res * 4 * smf.nu / smf.de), pre = 0;
    struct PT { size_t i; std::map<std::string, IniSec> ini; std::string name; };
    std::vector<PT> parsed;
    for (size_t i = 0; i < smf.tracks.size(); i++) {
        auto& tr = smf.tracks[i]; std::string all;
        for (auto& d : tr.texts) if (d.size() >= 8 && d[0] == 'D' && d[1] == 'M' && d[2] == ':' && d[7] == ':') all += d.substr(8);
        if (all.empty()) continue;
        auto ini = ParseIni(DecodeText(all));
        if (!IniSection(ini, "Common") && !IniSection(ini, "EventList")) continue;
        std::string nm = IniString(IniSection(ini, "Common"), "Name"); if (nm.empty()) nm = tr.name;
        if (!pre) pre = std::max(0.0, OrDefault(ToInt(IniString(IniSection(ini, "Master"), "PreMeasure")), 0)) * bar;
        parsed.push_back({ i, std::move(ini), nm });
    }
    if (parsed.empty()) throw ParseError("このファイルに VOCALOID のデータがありません");
    auto P = std::make_shared<Project>(); P->fmt = "VSQ";
    P->tm = MakeTempoMap(ShiftTempos(smf.tempos.empty() ? std::vector<std::pair<double, double>>{ { 0, 120 } } : smf.tempos, pre), res);
    const TempoMap& tm = P->tm;
    static const std::regex reId("^ID#\\d+$");
    for (auto& tr : parsed) {
        auto& ini = tr.ini; std::vector<Note> notes; std::vector<std::pair<double, double>> bends, sens;
        if (auto s = IniSection(ini, "PitchBendBPList")) for (auto& [k, v] : *s) bends.push_back({ OrDefault(ToInt(k), 0) - pre, OrDefault(ToNumber(v), 0) });
        if (auto s = IniSection(ini, "PitchBendSensBPList")) for (auto& [k, v] : *s) sens.push_back({ OrDefault(ToInt(k), 0) - pre, OrDefault(ToNumber(v), 0) });
        auto bf = MakeBendOffset(tm, 0, bends, sens);
        if (auto el = IniSection(ini, "EventList")) for (auto& [k, v] : *el) {
            double at = ToInt(k); std::string id = Trim(v);
            if (!std::regex_match(id, reId) || !std::isfinite(at)) continue;
            auto ev = IniSection(ini, id); if (!ev || IniString(ev, "Type") != "Anote") continue;
            double len = ToInt(IniString(ev, "Length")), num = ToInt(IniString(ev, "Note#"));
            if (!(len > 0) || !std::isfinite(num)) continue;
            double a = at - pre; std::string lh = IniString(ev, "LyricHandle"), lyric;
            if (!lh.empty() && IniSection(ini, lh)) lyric = FirstCsvField(IniString(IniSection(ini, lh), "L0"));
            double t0 = tm.t2s(a), t1 = tm.t2s(a + len);
            OffsetFn vf; std::string vh = IniString(ev, "VibratoHandle");
            if (!vh.empty() && IniSection(ini, vh)) {
                auto vs = IniSection(ini, vh);
                double vl = OrDefault(ToInt(IniString(vs, "Length")), len), delay = OrDefault(ToInt(IniString(ev, "VibratoDelay")), 0);
                double depth = ToNumber(IniString(vs, "StartDepth")), rate = ToNumber(IniString(vs, "StartRate"));
                double span = std::max(0.0, std::min(vl, len - delay));
                if (span > 0 && depth > 0) { Vib vb; vb.length = span / len * 100; vb.period = 1000 / (3 + (std::isfinite(rate) ? rate : 50) / 127 * 6); vb.depth = depth / 127 * 100; vb.in = 10; vb.out = 10; vf = MakeVibrato(t0, t1, vb); }
            }
            notes.push_back(MakeNote(t0, t1, num, CleanLyric(lyric), { bf, vf }));
        }
        if (!notes.empty()) { SortNotes(notes); AddTransitions(notes); P->tracks.push_back({ tr.name.empty() ? "Track " + std::to_string(tr.i) : tr.name, std::move(notes) }); }
    }
    return P;
}

// ------------------------------------------------------------------ NEUTRINO / MusicXML
struct NtLy { std::string t; bool rest; };
// NEUTRINO の歌詞を読む(br・pau・sil・sp は休符として扱う)
static NtLy NeutrinoLyric(const std::string& s, bool breath) {
    std::string t = Trim(s);
    static const std::regex reR("^(?:br\\d*|pau|sil|sp)$", std::regex::icase), reCl("^cl$", std::regex::icase);
    if (breath || std::regex_match(t, reR)) return { "", true };
    if (std::regex_match(t, reCl)) return { "", false };
    return { CleanLyric(t), false };
}
using F0Fn = std::function<double(double)>; // t -> Hz
// NEUTRINO の楽譜(score.xml)を読み、ノートとテンポにする
static void ParseNeutrinoScore(const std::string& text, F0Fn f0, TempoMap& tmOut, std::vector<Note>& notes) {
    pugi::xml_document doc; LoadXml(doc, text);
    auto root = doc.document_element(); if (!root || LocalName(root) != "Score") throw ParseError("NEUTRINO の楽譜ではありません");
    double res = OrDefault(AttrInt(root, "resolution"), 480);
    std::vector<std::pair<double, double>> tempos;
    for (auto t : FindByTag(root, "Tempo")) tempos.push_back({ OrDefault(AttrInt(t, "position"), 0), AttrNumber(t, "tempo") });
    tmOut = MakeTempoMap(tempos, res); const TempoMap& tm = tmOut;
    for (auto n : FindByTag(root, "Note")) {
        double pos = AttrInt(n, "position"), dur = AttrInt(n, "duration"), num = AttrInt(n, "note-number");
        if (!std::isfinite(pos) || !(dur > 0) || !std::isfinite(num)) continue;
        auto ly = NeutrinoLyric(n.attribute("lyric").value(), std::string(n.attribute("breath").value()) == "true");
        double t0 = tm.t2s(pos), t1 = tm.t2s(pos + dur);
        OffsetFn pf;
        if (f0) pf = [f0, num](double t) { double v = f0(t); return v > 0 ? 69 + 12 * log2(v / 440) - num : 0; };
        Note nn = MakeNote(t0, t1, num, ly.t, { pf }); if (ly.rest) nn.rest = true;
        notes.push_back(std::move(nn));
    }
    SortNotes(notes);
}
static F0Fn ntF0(const std::string& buf) {
    size_t n = buf.size() / 8; if (n < 2) return {};
    auto v = std::make_shared<std::vector<double>>(n); memcpy(v->data(), buf.data(), n * 8);
    int ok = 0; for (size_t i = 0; i < n; i += 7) if ((*v)[i] > 20 && (*v)[i] < 4000) ok++;
    if (!ok) return {};
    return [v](double t) -> double {
        auto& V = *v; double x = t / 0.01; long long i = (long long)floor(x);
        if (i < 0 || i + 1 >= (long long)V.size()) return 0;
        double a = V[i], b = V[i + 1]; if (!(a > 0)) return 0; if (!(b > 0)) return a;
        return exp(log(a) + (log(b) - log(a)) * (x - i));
    };
}
// NEUTRINO のプロジェクトフォルダの zip を読む
static std::shared_ptr<Project> ParseNeutrino(const std::string& buf, int depth = 0) {
    Zip zip(buf); if (!zip.ok) throw ParseError("zip ファイルではありません");
    auto names = zip.names();
    std::string sc;
    for (auto& n : names) { std::string l = ToLower(n); if (l == "edit/score.xml" || EndsWithNoCase(l, "/edit/score.xml")) { sc = n; break; } }
    if (sc.empty()) {
        if (depth < 2) for (auto& n : names) if (EndsWithNoCase(n, ".zip")) { std::string inner; if (zip.read(n, inner)) return ParseNeutrino(inner, depth + 1); }
        for (auto& n : names) { std::string l = ToLower(n); if (l == "score.xml" || EndsWithNoCase(l, "/score.xml")) { sc = n; break; } }
    }
    if (sc.empty()) throw ParseError("この zip の中に NEUTRINO のプロジェクトがありません。edit と render のフォルダがあるプロジェクトフォルダごと zip にしてください");
    std::string base = sc;
    if (EndsWithNoCase(base, "edit/score.xml")) base = base.substr(0, base.size() - 14); else base = base.substr(0, base.size() - 9);
    std::string pbName; for (auto& n : names) if (ToLower(n) == ToLower(base + "edit/pitch.bin")) { pbName = n; break; }
    F0Fn f0; if (!pbName.empty()) { std::string pb; if (zip.read(pbName, pb)) f0 = ntF0(pb); }
    std::string sct; zip.read(sc, sct);
    auto P = std::make_shared<Project>(); P->fmt = "NEUTRINO"; P->variant = f0 ? "with pitch" : "";
    Track t{ "Vocal", {} };
    ParseNeutrinoScore(DecodeText(sct), f0, P->tm, t.notes);
    std::string nm = base; if (!nm.empty() && nm.back() == '/') nm.pop_back(); size_t sl = nm.rfind('/'); if (sl != std::string::npos) nm = nm.substr(sl + 1);
    P->title = nm.empty() ? "NEUTRINO" : nm;
    P->tracks.push_back(std::move(t));
    return P;
}
// MusicXML(.musicxml / .xml)を読む
static std::shared_ptr<Project> ParseMusicXml(const std::string& text) {
    pugi::xml_document doc; LoadXml(doc, text);
    auto root = doc.document_element();
    if (!root || LocalName(root) != "score-partwise") throw ParseError("MusicXML の楽譜ではありません(score-partwise 形式だけに対応しています)");
    const double RES = 960; const std::map<std::string, int> STEP{ {"C",0},{"D",2},{"E",4},{"F",5},{"G",7},{"A",9},{"B",11} };
    std::map<std::string, std::string> names;
    for (auto sp : FindByTag(root, "score-part")) { auto pn = XmlChildren(sp, "part-name"); names[sp.attribute("id").value()] = pn.empty() ? "" : Trim(TextContent(pn[0])); }
    std::vector<std::pair<double, double>> tempos; std::set<std::pair<double, double>> seen;
    auto addTempo = [&](double tick, double bpm) { if (bpm > 0 && !seen.count({ tick, bpm })) { seen.insert({ tick, bpm }); tempos.push_back({ tick, bpm }); } };
    auto xmlNum = [](const pugi::xml_node& el, const char* tag, double d) { auto k = XmlChildren(el, tag); if (k.empty()) return d; double v = ToNumber(TextContent(k[0])); return std::isfinite(v) ? v : d; };
    struct RN { double start, end, midi; std::string lyric; };
    struct RP { std::string name; std::vector<RN> notes; };
    std::vector<RP> raw; int pi = 0;
    for (auto part : XmlChildren(root, "part")) {
        pi++; double pos = 0, div = 1; int last = -1; std::vector<RN> notes;
        for (auto m : XmlChildren(part, "measure")) {
            double top = pos;
            for (auto el : m.children()) {
                if (el.type() != pugi::node_element) continue;
                std::string tag = LocalName(el);
                auto tk = [&](double d) { return std::round(d * RES / div); };
                if (tag == "attributes") { double d = xmlNum(el, "divisions", div); div = d ? d : div; }
                else if (tag == "direction" || tag == "sound") {
                    pugi::xml_node s = tag == "sound" ? el : pugi::xml_node(); if (!s) { auto v = FindByTag(el, "sound"); if (!v.empty()) s = v[0]; }
                    if (s && s.attribute("tempo") && pi == 1) addTempo(pos, ToNumber(s.attribute("tempo").value()));
                } else if (tag == "forward") { pos += tk(xmlNum(el, "duration", 0)); top = std::max(top, pos); }
                else if (tag == "backup") pos -= tk(xmlNum(el, "duration", 0));
                else if (tag == "note") {
                    if (!XmlChildren(el, "grace").empty() || !XmlChildren(el, "chord").empty()) continue;
                    double ticks = tk(xmlNum(el, "duration", 0)); auto pv = XmlChildren(el, "pitch");
                    if (!pv.empty() && ticks > 0) {
                        auto pitch = pv[0]; auto st = XmlChildren(pitch, "step");
                        std::string stp = st.empty() ? "C" : Trim(TextContent(st[0])); for (auto& c : stp) c = (char)toupper((unsigned char)c);
                        double midi = (xmlNum(pitch, "octave", 4) + 1) * 12 + (STEP.count(stp) ? STEP.at(stp) : 0) + xmlNum(pitch, "alter", 0);
                        bool stop = false; for (auto t : XmlChildren(el, "tie")) if (std::string(t.attribute("type").value()) == "stop") stop = true;
                        if (stop && last >= 0 && notes[last].midi == midi && notes[last].end == pos) notes[last].end += ticks;
                        else {
                            auto ly = XmlChildren(el, "lyric"); std::string txt;
                            if (!ly.empty()) { auto tx = XmlChildren(ly[0], "text"); if (!tx.empty()) txt = TextContent(tx[0]); }
                            notes.push_back({ pos, pos + ticks, midi, txt }); last = (int)notes.size() - 1;
                        }
                    }
                    pos += ticks; top = std::max(top, pos);
                }
            }
            pos = std::max(pos, top);
        }
        if (!notes.empty()) { std::string nm = names[part.attribute("id").value()]; raw.push_back({ nm.empty() ? "Part " + std::to_string(pi) : nm, std::move(notes) }); }
    }
    if (raw.empty()) throw ParseError("ノートが見つかりません");
    auto P = std::make_shared<Project>(); P->fmt = "MusicXML";
    P->tm = MakeTempoMap(tempos.empty() ? std::vector<std::pair<double, double>>{ { 0, 120 } } : tempos, RES); const TempoMap& tm = P->tm;
    for (auto& r : raw) {
        Track t{ r.name, {} };
        for (auto& n : r.notes) { auto ly = NeutrinoLyric(n.lyric, false); Note nn = MakeNote(tm.t2s(n.start), tm.t2s(n.end), n.midi, ly.t, {}); if (ly.rest) nn.rest = true; t.notes.push_back(std::move(nn)); }
        P->tracks.push_back(std::move(t));
    }
    return P;
}
// 圧縮された MusicXML(.mxl)を読む
static std::shared_ptr<Project> ParseMxl(const std::string& buf) {
    Zip zip(buf); if (!zip.ok) throw ParseError("zip ファイルではありません");
    std::string path, c;
    if (zip.read("META-INF/container.xml", c)) { static const std::regex re("full-path=\"([^\"]+)\""); std::smatch m; if (std::regex_search(c, m, re)) path = m[1]; }
    std::string f;
    if (!path.empty() && zip.read(path, f)) return ParseMusicXml(DecodeText(f));
    for (auto& n : zip.names()) if (n.rfind("META-INF/", 0) != 0 && (EndsWithNoCase(n, ".xml") || EndsWithNoCase(n, ".musicxml"))) { zip.read(n, f); return ParseMusicXml(DecodeText(f)); }
    throw ParseError("この圧縮 MusicXML の中に楽譜がありません");
}

// ------------------------------------------------------------------ 入り口(拡張子で形式を選ぶ)
static std::string ReadFileBytes(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("ファイルを開けませんでした");
    LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
    std::string buf((size_t)sz.QuadPart, '\0'); DWORD rd = 0; size_t off = 0;
    while (off < buf.size()) { DWORD want = (DWORD)std::min<size_t>(buf.size() - off, 1 << 30); if (!ReadFile(h, buf.data() + off, want, &rd, nullptr) || rd == 0) break; off += rd; }
    CloseHandle(h); buf.resize(off);
    return buf;
}

// PF を拡張子で見分けて読む(読めなければ理由つきの例外)
std::shared_ptr<Project> ParseProjectFile(const std::wstring& path, double bendRange, bool estimate) {
    g_estimate = estimate;
    std::wstring wext; size_t dot = path.rfind(L'.'); if (dot != std::wstring::npos) wext = path.substr(dot + 1);
    std::string ext = ToLower(ToUtf8(wext));
    static const std::map<std::string, std::string> KIND{
        {"ustx","OpenUtau のプロジェクト"},{"ust","UST ファイル"},{"mid","MIDI ファイル"},{"midi","MIDI ファイル"},{"vsq","VOCALOID 2 のプロジェクト"},{"vsqx","VOCALOID 4 のプロジェクト"},
        {"vpr","VOCALOID 6 のプロジェクト"},{"vprx","VOCALOID 7 のプロジェクト"},{"svp","Synthesizer V のプロジェクト"},{"ccs","CeVIO のプロジェクト"},{"tssln","VoiSona のプロジェクト"},
        {"zip","NEUTRINO のプロジェクト"},{"ntpj","NEUTRINO のプロジェクト"},{"xml","MusicXML か NEUTRINO の楽譜"},{"musicxml","MusicXML ファイル"},{"mxl","圧縮された MusicXML ファイル"} };
    if (!KIND.count(ext)) throw ParseError("対応していない形式です: ." + ext);
    std::string buf = ReadFileBytes(path);
    if (buf.empty()) throw std::runtime_error("ファイルが空です");
    std::shared_ptr<Project> r;
    try {
        if (ext == "ustx") r = ParseUstx(DecodeText(buf));
        else if (ext == "ust") r = ParseUst(buf);
        else if (ext == "mid" || ext == "midi") r = ParseMidi(buf, bendRange);
        else if (ext == "vsq") r = ParseVsq(buf);
        else if (ext == "vsqx") r = ParseVsqx(DecodeText(buf));
        else if (ext == "vpr" || ext == "vprx") r = ParseVpr(buf, ext == "vprx");
        else if (ext == "svp") r = ParseSvp(buf);
        else if (ext == "ccs") r = ParseCcs(DecodeText(buf));
        else if (ext == "zip") r = ParseNeutrino(buf);
        else if (ext == "ntpj") throw ParseError(".ntpj ファイルには、ほかのファイルの場所しか入っていません。NEUTRINO のプロジェクトフォルダごと zip にして、その .zip を指定してください");
        else if (ext == "mxl") r = ParseMxl(buf);
        else if (ext == "xml" || ext == "musicxml") {
            std::string txt = DecodeText(buf);
            std::string head = txt.substr(0, 600), head2 = txt.substr(0, 2000);
            if (std::regex_search(head, std::regex("<Score[\\s>]")) && head2.find("score-partwise") == std::string::npos) {
                r = std::make_shared<Project>(); r->fmt = "NEUTRINO"; Track t{ "Vocal", {} }; ParseNeutrinoScore(txt, {}, r->tm, t.notes); r->tracks.push_back(std::move(t));
            } else r = ParseMusicXml(txt);
        } else r = ParseTssln(buf);
    } catch (const ParseError&) {
        // そのまま見せるエラー
        throw;
    } catch (const std::exception& e) {
        // それ以外は「〜ではないか、壊れています」に包む
        std::string m = e.what();
        throw std::runtime_error(KIND.at(ext) + "ではないか、ファイルが壊れています (" + m + ")");
    }
    std::vector<Track> keep; for (auto& t : r->tracks) if (!t.notes.empty()) keep.push_back(std::move(t));
    r->tracks = std::move(keep);
    if (r->tracks.empty()) throw ParseError("ノートが見つかりません");
    static uint64_t serial = 0; r->serial = ++serial;
    return r;
}

} // namespace uv
