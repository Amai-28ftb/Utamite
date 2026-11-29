// Utamite - データの形(PF を読み込んだ結果)
// UtaViewer (https://github.com/ryder-flyder/utaviewer, MIT License, (c) 2026 ryderflyder) を元にしています。
#pragma once
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <cstdint>

namespace uv {

struct TempoSeg { double tick, sec, bpm; };

struct TempoMap {
    std::vector<TempoSeg> segs;
    double res = 480;
    double t2s(double tick) const;
    double s2t(double s) const;
    bool valid() const { return !segs.empty(); }
};
TempoMap MakeTempoMap(std::vector<std::pair<double, double>> list /* tick,bpm */, double res);

// サンプリングしたピッチカーブ。v[i] は a + i*step 秒の音の高さ(半音単位の絶対値)
struct Curve {
    double a = 0, step = 0.01;
    std::vector<float> v;
    bool empty() const { return v.empty(); }
};

// UTAU の歌詞の読み方
struct ULyric { std::string t; std::string k; }; // k: lyric(歌詞) / hold(伸ばし) / conn(つなぎ) / rest(休符)

struct Note {
    double t0 = 0, t1 = 0;
    double pitch = 60;
    std::string lyric;
    std::string phon;        // PF に保存されている音素(SV / VOCALOID)
    bool rest = false;
    bool conn = false;
    Curve curve;
    // UTAU: 歌詞の両方の読み方
    bool hasU = false;
    ULyric uk;
    std::string uOld;
    bool uOldRest = false;
    // UTAU: エンベロープの点(曲の時刻(秒), 音量(%))。.ust の時だけ入る
    std::vector<std::pair<double, double>> env;
};

struct Track {
    std::string name;
    std::vector<Note> notes;
    int64_t color = -1;      // PF に保存されているトラックの色(0xRRGGBB)、-1 = 無し
};

struct Project {
    uint64_t serial = 0; // 読み込むたびに変わる番号
    std::string fmt, variant, title;
    TempoMap tm;
    std::vector<Track> tracks;
};

using OffsetFn = std::function<double(double)>;

Note MakeNote(double t0, double t1, double pitch, const std::string& lyric, const std::vector<OffsetFn>& offs);

// 読めなかった時は理由つきの std::runtime_error を投げる
std::shared_ptr<Project> ParseProjectFile(const std::wstring& path, double bendRange, bool estimate = false);

// UTF-8 の変換
std::string ToUtf8(const std::wstring& w);
std::wstring FromUtf8(const std::string& s);
std::string DecodeText(const std::string& bytes); // UTF-8 か Shift_JIS -> UTF-8

} // namespace uv
