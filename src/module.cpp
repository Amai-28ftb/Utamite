// Utamite - obj2用 ピアノロール表示スクリプトモジュール(歌声合成ソフトのプロジェクトファイル(PF)を解析して、ピッチカーブと歌詞つきのピアノロールを描く)
// UtaViewer (https://github.com/ryder-flyder/utaviewer, MIT License, (c) 2026 ryderflyder) を元にしています。
// Lua側の使い方: local Utamite_module = obj.module("Utamite")
//   local ok, message = Utamite_module.render(pixel_data, w, h, project_file, song_time, render_options)
//   local w, h = Utamite_module.textlyricssize(text, from_file, time, index, draw_options)
//   local ok, message = Utamite_module.textlyrics(pixel_data, w, h, text, from_file, time, index, draw_options)
//   local duration, format, track_names = Utamite_module.info(project_file, bend_range, estimate)
//   local audio_path, open_ratio, phoneme = Utamite_module.lipsync(project_file, time, render_options, track, consonant_sec, ...)
//   -- render_options / draw_options は設定値の表(キー名は ReadOptions / ReadTextLyricsArgs を参照)
// ※プリコンパイル済みヘッダーを使わない設定を前提にしています。

#include <cstdint>
#include <cstdio>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "module2.h"
#include "logger2.h"
#include "model.h"
#include "render.h"
#include "lipsync.h"

using namespace uv;

static LOG_HANDLE* g_logger = nullptr;

static const int kMaxProjectCache = 16;     // 覚えておく PF の数(超えたら全部捨てる)
static const int kMaxLipCache = 32;         // 覚えておく口パクの数
static const int kMaxTextFileCache = 16;    // 覚えておく歌詞ファイルの数
static const int kCustomThemePreset = 99;   // テーマ設定(〜風) を使う時に obj2 から渡されるテーマの値

// AviUtl2 のログにメッセージを書く
static void LogWrite(const std::wstring& message) {
    if (g_logger) g_logger->log(g_logger, message.c_str());
}

// 引数の個数が足りているか確認し、不足していればLua側にエラーを返す
static bool RequireParamCount(SCRIPT_MODULE_PARAM* param, int required, const char* errorMessage) {
    if (param->get_param_num() < required) {
        param->set_error(errorMessage);
        return false;
    }
    return true;
}

// 失敗した時の戻り値(false と理由)をLua側に返す
static void PushFailure(SCRIPT_MODULE_PARAM* param, const std::string& message) {
    param->push_result_boolean(false);
    param->push_result_string(message.c_str());
}

// ------------------------------------------------------------------ PF のキャッシュ
// ファイルごとのキャッシュ(更新日時・サイズ・ベンド幅・推定の有無が同じなら読み直さない)
struct ProjectCacheEntry {
    FILETIME lastWrite{};
    ULONGLONG fileSize = 0;
    double bendRange = 2;
    bool estimate = false;
    std::shared_ptr<Project> project;
    std::string error;
};

static std::map<std::wstring, ProjectCacheEntry> g_projectCache; // キー: PF のパス
static std::mutex g_cacheMutex;

// PF をキャッシュから引く。無ければ(または保存し直されていれば)読み込んで解析する
static std::shared_ptr<Project> GetProject(const std::string& pathUtf8, double bendRange, bool estimate, std::string& error) {
    std::wstring path = FromUtf8(pathUtf8);
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)) {
        error = "PF が見つかりません";
        return nullptr;
    }
    ULONGLONG fileSize = ((ULONGLONG)attributes.nFileSizeHigh << 32) | attributes.nFileSizeLow;

    std::lock_guard<std::mutex> lock(g_cacheMutex);
    auto it = g_projectCache.find(path);
    if (it != g_projectCache.end()) {
        const ProjectCacheEntry& cached = it->second;
        bool sameFile = CompareFileTime(&cached.lastWrite, &attributes.ftLastWriteTime) == 0 && cached.fileSize == fileSize;
        if (sameFile && cached.bendRange == bendRange && cached.estimate == estimate) {
            error = cached.error;
            return cached.project;
        }
    }

    ProjectCacheEntry entry;
    entry.lastWrite = attributes.ftLastWriteTime;
    entry.fileSize = fileSize;
    entry.bendRange = bendRange;
    entry.estimate = estimate;
    try {
        entry.project = ParseProjectFile(path, bendRange, estimate);
    } catch (const std::exception& exception) {
        entry.error = exception.what();
    }

    if ((int)g_projectCache.size() > kMaxProjectCache) g_projectCache.clear();
    if (entry.project) {
        std::wstringstream message;
        message << L"[Utamite] loaded " << path << L" (" << FromUtf8(entry.project->fmt) << L", " << entry.project->tracks.size() << L" tracks)";
        LogWrite(message.str());
    } else {
        LogWrite(L"[Utamite] " + FromUtf8(entry.error));
    }
    g_projectCache[path] = entry;
    error = entry.error;
    return entry.project;
}

// ------------------------------------------------------------------ 設定値の読み込み
// "1,3 5" のような番号の並びを、0始まりの番号の配列にする(base を引く)
static std::vector<int> ParseNumberList(const char* text, int base) {
    std::vector<int> numbers;
    if (!text) return numbers;
    std::string digits;
    auto flush = [&] {
        if (digits.empty()) return;
        int value = atoi(digits.c_str()) - base;
        if (value >= 0) numbers.push_back(value);
        digits.clear();
    };
    for (const char* p = text; *p; p++) {
        if (*p >= '0' && *p <= '9') digits += *p;
        else flush();
    }
    flush();
    return numbers;
}

// テーマ設定の図形名(「三角形」など)を、描画側の図形番号にする(0 = 円)
static int ShapeNumber(const std::string& shapeName) {
    if (shapeName.find("三角") != std::string::npos) return 3;
    if (shapeName.find("四角") != std::string::npos) return 4;
    if (shapeName.find("五角") != std::string::npos) return 5;
    if (shapeName.find("六角") != std::string::npos) return 6;
    if (shapeName.find("星") != std::string::npos) return 10;
    return 0;
}

// "0,0.12,0.5,…" のような軌道の形(0〜1)を配列にする(2点未満なら空 = 標準の動き)
static std::vector<float> ParseCurve(const std::string& text) {
    std::vector<float> values;
    std::string number;
    for (char ch : text) {
        if (ch == ',') {
            if (!number.empty()) values.push_back((float)atof(number.c_str()));
            number.clear();
        } else {
            number += ch;
        }
    }
    if (!number.empty()) values.push_back((float)atof(number.c_str()));
    if (values.size() < 2) values.clear();
    return values;
}

// obj2 から渡された描画設定の表(引数 index 番目)を Opts にする
static Opts ReadOptions(SCRIPT_MODULE_PARAM* param, int index) {
    Opts opts;
    auto getNumber = [&](const char* key) { return param->get_param_table_double(index, key); };
    auto getInt = [&](const char* key) { return (int)std::lround(param->get_param_table_double(index, key)); };
    auto getBool = [&](const char* key) { return param->get_param_table_boolean(index, key); };
    auto getString = [&](const char* key) {
        const char* text = param->get_param_table_string(index, key);
        return text ? std::string(text) : std::string();
    };
    // 色(0xRRGGBB)。空欄(-1)なら -1 のまま = トラックの色・自動の色
    auto getColor = [&](const std::string& key) {
        double value = getNumber(key.c_str());
        return value >= 0 ? (int64_t)std::llround(value) & 0xffffff : (int64_t)-1;
    };

    // テーマ
    opts.preset = getInt("preset");
    if (opts.preset == kCustomThemePreset) {
        // テーマ設定(〜風) の色(空欄の色は初期値のまま)
        opts.custom = true;
        opts.preset = 1;
        auto setColor = [&](const char* key, uint32_t& destination) {
            double value = getNumber(key);
            if (value >= 0) destination = (uint32_t)std::llround(value) & 0xffffff;
        };
        setColor("tbg1", opts.cBg1);
        setColor("tbg2", opts.cBg2);
        setColor("tgrid", opts.cGrid);
        setColor("trowin", opts.cRowIn);
        setColor("trowout", opts.cRowOut);
        setColor("tkeyw", opts.cKeyW);
        setColor("tkeyb", opts.cKeyB);
        setColor("ttext", opts.cText);
        setColor("tplay", opts.cPlay);
        setColor("thi", opts.cHi);
        setColor("tpitch", opts.cPitch);
        setColor("tact", opts.cAct);
        opts.cRowInA = getNumber("trowina");
        opts.cRowOutA = getNumber("trowouta");
        // トラック1〜6の色(空欄 = PF の色、無ければ真似するエディタの色)
        const char* trackColorKeys[] = { "tc1", "tc2", "tc3", "tc4", "tc5", "tc6" };
        for (int i = 0; i < 6; i++) {
            double value = getNumber(trackColorKeys[i]);
            opts.cPalSet[i] = value >= 0;
            opts.cPal.push_back(value >= 0 ? (uint32_t)std::llround(value) & 0xffffff : 0);
        }
        opts.customBase = getInt("tbase");
        // エンベロープの設定(テーマ設定(UTAU風) の時だけ obj2 が渡す)
        if (getBool("tenvset")) {
            opts.envFromUst = getBool("tenvust");
            opts.envStartMs = getNumber("tenvsms");
            opts.envStartDeg = getNumber("tenvsdeg");
            opts.envEndMs = getNumber("tenvems");
            opts.envEndDeg = getNumber("tenvedeg");
        }
        // 音ごとに行の色を変える
        opts.cRowTint = getBool("trowtint");
        opts.cRowsA = getNumber("trowsa");
        for (int i = 0; i < 12; i++) {
            std::string key = "trow" + std::to_string(i);
            setColor(key.c_str(), opts.cRows[i]);
        }
        // 発音前・発音中・発音後の色と明るさ
        for (int state = 0; state < 3; state++) {
            std::string suffix = std::to_string(state);
            opts.noteCol[state] = getColor("tnote" + suffix);
            opts.noteBri[state] = getNumber(("tnoteb" + suffix).c_str());
            opts.lineCol[state] = getColor("tline" + suffix);
            opts.lineBri[state] = getNumber(("tlineb" + suffix).c_str());
            opts.lyCol[state] = getColor("tly" + suffix);
        }
        opts.markerCol = getColor("tmarker");
        opts.particleCol = getColor("tparticle");
        opts.lyOutC = getColor("tlyout");
        opts.pfColorFirst = getBool("tpffirst");
        opts.litCol = getColor("tlit");
        opts.progressCol = getColor("tprogress");
        opts.flashAmt = getNumber("tflash");
    }
    opts.light = getBool("light");
    opts.bgMode = getInt("bgmode");
    opts.presetFx = getBool("presetfx");

    // ノート
    opts.highlight = getBool("highlight");
    opts.flash = getBool("flash");
    opts.progress = getBool("progress");
    opts.glow = getNumber("glow");
    opts.glowColor = getInt("glowcolor");
    opts.sparks = getBool("sparks");
    opts.pulse = getBool("pulse");
    opts.noteH = getNumber("noteh");
    opts.round = getNumber("round");
    opts.outline = getNumber("outline");
    opts.dim = getNumber("dim");

    // ピッチカーブ
    opts.pitch = getBool("pitch");
    opts.pitchMode = getInt("pitchmode");
    opts.pitchColor = getInt("pitchcolor");
    opts.pitchW = getNumber("pitchw");
    opts.trail = getNumber("trail");
    opts.head = getBool("head");
    opts.lineGapDiv = getInt("linegap");
    opts.showPast = getBool("lpast");
    opts.showCur = getBool("lcur");
    opts.showPre = getBool("lpre");
    opts.pastFade = getNumber("pastfade");
    opts.preFade = getNumber("prefade");

    // ノートの歌詞
    opts.lyrics = getBool("lyrics");
    opts.utauClean = getBool("utauclean");
    opts.lyricMode = getInt("lyricmode");
    opts.lyricSize = getNumber("lyricsize");
    std::string font = getString("font");
    if (!font.empty()) opts.font = FromUtf8(font);
    opts.lyWeight = getInt("lyweight");
    opts.lyColor = getInt("lycolor");
    opts.lyColorC = (uint32_t)getInt("lycolorc");
    opts.lyColorMode = getInt("lycolormode");
    opts.lyOut = getNumber("lyout");
    opts.lyShadow = getBool("lyshadow");
    opts.lyricPx = getNumber("lyricpx");
    opts.lyricSource = getInt("lyricsrc");

    // ピアノロール
    opts.rowTint = getBool("rowtint");
    opts.keys = getBool("keys");
    opts.grid = getBool("grid");
    opts.window = getNumber("window");
    opts.playPos = getNumber("playpos");
    opts.gridDiv = getInt("griddiv");
    opts.follow = getBool("follow");
    opts.followSens = getNumber("followsens");
    opts.range = getNumber("range");
    opts.scroll = getNumber("scroll");
    opts.barLines = getBool("barlines");
    opts.beatDiv = getInt("beatdiv");
    opts.rangePct = getNumber("rangepct");
    if (!(opts.rangePct > 0)) opts.rangePct = 100;
    opts.scrollPct = getNumber("scrollpct");
    opts.pad = 1;
    opts.followMargin = getNumber("fmargin");
    opts.followAhead = getNumber("fahead");
    opts.followSmooth = getNumber("fsmooth");
    if (!(opts.followSmooth > 0)) opts.followSmooth = 0.6;
    opts.pageMode = getInt("motion") == 1;
    opts.pageBars = getNumber("pagebars");
    opts.pageSlide = getNumber("pageslide");
    int rowKey = getInt("rowkey");
    opts.rows = rowKey > 0;
    opts.rowKey = rowKey > 0 ? (rowKey - 1) % 12 : 0;

    // 再生バー・再生箇所・パーティクル
    opts.headShape = ShapeNumber(getString("headshape"));
    opts.headSize = getNumber("headsize");
    opts.headLine = getNumber("headline");
    opts.headMask = getBool("headmask");
    opts.headAspect = getNumber("headaspect");
    opts.showPlayhead = getBool("showplay");
    opts.pShape = ShapeNumber(getString("pshape"));
    opts.pColor = getInt("pcolor");
    opts.pSize = getNumber("psize");
    opts.pRate = getNumber("prate");
    opts.pFlow = getNumber("pflow");

    // 発音前・発音中・発音後の表示(歌詞の色と縁取りの色はテーマ設定から)
    opts.noteSplit = getBool("nsplit");
    opts.lineSplit = getBool("lsplit");
    opts.showNotePast = getBool("npast");
    opts.showNoteCur = getBool("ncur");
    opts.showNotePre = getBool("npre");
    opts.stateMode = getInt("statemode");
    opts.zoneNote = getNumber("zonen");
    opts.zoneLine = getNumber("zonel");
    opts.noteDimWhich = getInt("notedimw");
    opts.noteDim = getNumber("notedim");
    opts.lineDimWhich = getInt("linedimw");
    opts.lineDim = getNumber("linedim");

    // グロー用の描き直し(only = 描く要素, onlytrack = 1始まりのトラック番号)
    opts.onlyMask = getInt("only");
    opts.onlyTrack = getInt("onlytrack") - 1;

    // 歌詞の枠(配布版では使っていない)
    opts.lyrShow = getBool("lyrshow");
    opts.lyrPos = getInt("lyrpos");
    opts.lyrSize = getNumber("lyrsize");
    opts.lyrKaraoke = getBool("lyrkaraoke");
    opts.lyrBox = getBool("lyrbox");
    opts.lyrNext = getBool("lyrnext");
    opts.lyr2 = getBool("lyr2") ? 1 : 0;
    opts.lbKStyle = getInt("lbkstyle");
    opts.lbPanelA = getNumber("lbpanela");
    opts.lbUnsung = getNumber("lbunsung");
    if (opts.lyrShow) {
        std::string boxFont = getString("lbfont");
        if (!boxFont.empty()) opts.lbFont = FromUtf8(boxFont);
        int boxWeight = getInt("lbweight");
        if (boxWeight >= 100) opts.lbWeight = boxWeight;
        opts.lbSungC = (int64_t)std::llround(getNumber("lbsungc"));
        opts.lbIdleC = (int64_t)std::llround(getNumber("lbidlec"));
        opts.lbPanelC = (int64_t)std::llround(getNumber("lbpanelc"));
        opts.lbLineMode = getInt("lblinemode");
        double lineGapSec = getNumber("lbgap");
        if (lineGapSec > 0) opts.lbGap = lineGapSec;
        int maxNotes = getInt("lbmaxnotes");
        if (maxNotes > 0) opts.lbMaxNotes = maxNotes;
        double boxWidth = getNumber("lbwidth");
        if (boxWidth > 0) opts.lbWidth = boxWidth;
        opts.lyrPrev = getBool("lyrprev");
        opts.lbSwitch = getInt("lbswitch");
        opts.lbX = getNumber("lbx");
        opts.lbStay = getBool("lbstay");
        opts.lbTrack = getNumber("lbtrack");
        opts.lbLineGap = getNumber("lblinegap");
        double textPercent = getNumber("lbtextpct");
        if (textPercent > 0) opts.lbTextPct = textPercent;
        opts.lbPrevC = (int64_t)std::llround(getNumber("lbprevc"));
        opts.lbNextC = (int64_t)std::llround(getNumber("lbnextc"));
    }

    // 歌詞アニメーション
    opts.lyrAnim = getBool("lanim");
    if (opts.lyrAnim) {
        opts.laTrack = getInt("latrack") - 1;
        opts.laDelay = std::max(0.0, getNumber("ladelay"));
        opts.laColPre = (int64_t)std::llround(getNumber("lacolpre"));
        opts.laColCur = (int64_t)std::llround(getNumber("lacolcur"));
        opts.laColPost = (int64_t)std::llround(getNumber("lacolpost"));
        opts.laZoom = getNumber("lazoom");
        if (!(opts.laZoom > 0)) opts.laZoom = 100;
        opts.laHeight = getNumber("laheight");
        opts.laUp = std::max(0.01, getNumber("lauptime"));
        opts.laFloatAmp = getNumber("lafamp");
        opts.laFloatPeriod = std::max(0.05, getNumber("lafperiod"));
        opts.laDown = std::max(0.01, getNumber("ladowntime"));
        opts.laCurveUp = ParseCurve(getString("laupcurve"));
        opts.laCurveDown = ParseCurve(getString("ladowncurve"));
    }

    // トラック
    opts.trackSel = ParseNumberList(param->get_param_table_string(index, "tracks"), 1);
    opts.lyrTrack = getInt("lyrtrack") - 1;
    opts.bend = getNumber("bend");
    if (!(opts.bend > 0)) opts.bend = 2;
    opts.estimate = getBool("estimate");
    const char* trackColorKeys[] = { "col1", "col2", "col3", "col4", "col5", "col6", "col7", "col8" };
    for (auto key : trackColorKeys) opts.trackColors.push_back((int64_t)std::llround(param->get_param_table_double(index, key)));

    // おかしな値の補正
    if (!(opts.window >= 0.5)) opts.window = 6;
    if (!(opts.noteH > 0)) opts.noteH = 78;
    if (!(opts.range >= 0)) opts.range = 0;
    opts.playPos = std::min(100.0, std::max(0.0, opts.playPos));
    return opts;
}

// ------------------------------------------------------------------ Lua関数
// Lua関数: render(data, w, h, path, time, opts)。PF の time 秒目のピアノロールを画像(data)に描く。戻り値は ok, message
void render(SCRIPT_MODULE_PARAM* param) {
    if (!RequireParamCount(param, 6, "引数が不足しています (data, w, h, path, time, opts が必要です)")) {
        return;
    }
    auto pixels = (uint8_t*)param->get_param_data(0);
    int width = param->get_param_int(1);
    int height = param->get_param_int(2);
    const char* path = param->get_param_string(3);
    double songTime = param->get_param_double(4);
    if (!pixels || width <= 0 || height <= 0) {
        PushFailure(param, "画像のバッファが不正です");
        return;
    }

    Opts opts = ReadOptions(param, 5);
    std::string error;
    auto project = GetProject(path ? path : "", opts.bend, opts.estimate, error);
    if (!project) {
        PushFailure(param, error);
        return;
    }
    if (!RenderFrame(*project, opts, songTime, width, height, pixels, error)) {
        PushFailure(param, error);
        return;
    }
    param->push_result_boolean(true);
    param->push_result_string("");
}

// ------------------------------------------------------------------ 口パク(PSDToolKit連携)
// 歌っている歌詞を、.lab ファイルのような音素の区間にする(各モーラの頭に子音、その後に母音)
struct LipCacheEntry {
    uint64_t serial = 0;        // 読み込んだ PF の番号(PF を保存し直すと変わる)
    std::vector<LipSeg> segments;
    std::wstring wavPath;       // PSDToolKit に渡す音声のパス(同じ名前の .lab を読ませる)
};

static std::map<std::wstring, LipCacheEntry> g_lipCache; // キー: PF のパス + 設定
static std::mutex g_lipMutex;

// 歌詞の数が一番多いトラックの番号(0始まり)を返す
static int FindLyricTrack(const Project& project) {
    int bestTrack = 0;
    int bestCount = -1;
    for (size_t i = 0; i < project.tracks.size(); i++) {
        int count = 0;
        for (auto& note : project.tracks[i].notes) {
            if (!note.rest && !note.lyric.empty()) count++;
        }
        if (count > bestCount) {
            bestCount = count;
            bestTrack = (int)i;
        }
    }
    return bestTrack;
}

// .lab の中身(HTK の単位: 100ns)を base + ".lab" に書き出す
static bool WriteLabFile(const std::wstring& basePath, const std::string& labText) {
    HANDLE file = CreateFileW((basePath + L".lab").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(file, labText.data(), (DWORD)labText.size(), &written, nullptr);
    CloseHandle(file);
    return ok && written == labText.size();
}

// Lua関数: lipsync(path, time, opts, track, consonantSec [, lipCloseSec, destination, closeMode, plosive, closeAt])
//   戻り値: wav のパス(同じ名前の .lab を書き出す), 口の開き(0〜1), 音素
//   track: 1始まり(0 なら歌詞の一番多いトラック), destination: .lab の保存先(0 = 一時フォルダ / 1 = PF と同じ場所)
void lipsync(SCRIPT_MODULE_PARAM* param) {
    if (!RequireParamCount(param, 5, "引数が不足しています (path, time, opts, track, consonantSec が必要です)")) {
        return;
    }
    int paramNum = param->get_param_num();
    const char* path = param->get_param_string(0);
    double songTime = param->get_param_double(1);
    Opts opts = ReadOptions(param, 2);
    int track = param->get_param_int(3);
    double consonantSec = std::max(0.0, param->get_param_double(4));
    double lipCloseSec = (paramNum > 5) ? std::max(0.0, param->get_param_double(5)) : 0.08;
    int destination = (paramNum > 6) ? param->get_param_int(6) : 0;
    int closeMode = (paramNum > 7) ? param->get_param_int(7) : 0;          // 口の閉じ方
    bool plosive = (paramNum > 8) ? param->get_param_boolean(8) : true;    // 破裂音の前に口を閉じる
    int closeAt = (paramNum > 9) ? param->get_param_int(9) : 0;            // 口を閉じるタイミング(0 = 前の発音の最後 / 1 = 次の発音の頭)

    std::string error;
    auto project = GetProject(path ? path : "", opts.bend, opts.estimate, error);
    if (!project || project->tracks.empty()) {
        param->push_result_string("");
        param->push_result_double(0);
        param->push_result_string("pau");
        return;
    }
    int trackIndex = track - 1;
    if (trackIndex < 0 || trackIndex >= (int)project->tracks.size()) trackIndex = FindLyricTrack(*project);

    std::wstring key = FromUtf8(path ? path : "") + L"|" + std::to_wstring(trackIndex)
        + L"|" + std::to_wstring((int)std::lround(consonantSec * 1000)) + L"|" + std::to_wstring((int)std::lround(lipCloseSec * 1000))
        + L"|" + std::to_wstring(destination) + L"|" + std::to_wstring(closeMode) + (plosive ? L"p" : L"") + std::to_wstring(closeAt);

    std::lock_guard<std::mutex> lock(g_lipMutex);
    LipCacheEntry& entry = g_lipCache[key];
    if (entry.serial != project->serial || entry.wavPath.empty()) {
        // PF が読み直された時(= 保存し直された時)に .lab を書き直す
        entry.serial = project->serial;
        entry.segments = LipSegments(project->tracks[trackIndex], consonantSec, lipCloseSec, closeMode, plosive, closeAt);
        std::string labText;
        for (auto& segment : entry.segments) {
            char line[96];
            snprintf(line, sizeof line, "%lld %lld %s\n", (long long)std::llround(segment.t0 * 1e7), (long long)std::llround(segment.t1 * 1e7), segment.ph.c_str());
            labText += line;
        }

        // PSDToolKit は「音声ファイル名(拡張子なし).lab」を読むので、"<base>.wav" を渡す
        std::wstring basePath;
        std::wstring projectPath = FromUtf8(path ? path : "");
        bool written = false;
        if (destination == 1) {
            // PF と同じ場所: "<PF名>_Utamite_tr<トラック番号>.lab"
            size_t slash = projectPath.find_last_of(L"\\/");
            size_t dot = projectPath.find_last_of(L'.');
            std::wstring folder = (slash == std::wstring::npos) ? L"." : projectPath.substr(0, slash);
            std::wstring stem = projectPath.substr(slash == std::wstring::npos ? 0 : slash + 1);
            if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash)) stem = projectPath.substr(slash + 1, dot - slash - 1);
            basePath = folder + L"\\" + stem + L"_Utamite_tr" + std::to_wstring(trackIndex + 1);
            written = WriteLabFile(basePath, labText);
        }
        if (!written) {
            // 一時フォルダ(PF の場所に書けない時もこちら)
            wchar_t tempPath[MAX_PATH];
            GetTempPathW(MAX_PATH, tempPath);
            std::wstring folder = std::wstring(tempPath) + L"Utamite";
            CreateDirectoryW(folder.c_str(), nullptr);
            uint64_t hash = 1469598103934665603ull;
            for (wchar_t ch : key) {
                hash ^= (uint64_t)ch;
                hash *= 1099511628211ull;
            }
            wchar_t fileName[64];
            swprintf(fileName, 64, L"\\lip_%016llx", (unsigned long long)hash);
            basePath = folder + fileName;
            WriteLabFile(basePath, labText);
        }
        entry.wavPath = basePath + L".wav";
        if ((int)g_lipCache.size() > kMaxLipCache) {
            LipCacheEntry keep = entry;
            g_lipCache.clear();
            g_lipCache[key] = keep;
        }
    }

    // 今の時刻の音素
    LipCacheEntry& current = g_lipCache[key];
    std::string phoneme = "pau";
    auto it = std::upper_bound(current.segments.begin(), current.segments.end(), songTime,
        [](double t, const LipSeg& segment) { return t < segment.t0; });
    if (it != current.segments.begin()) {
        --it;
        if (songTime < it->t1) phoneme = it->ph;
    }
    param->push_result_string(ToUtf8(current.wavPath).c_str());
    param->push_result_double(MouthOpenness(phoneme));
    param->push_result_string(phoneme.c_str());
}

// Lua関数: info(path [, bendRange, estimate])。戻り値は 曲の長さ(秒), 形式, トラック名(1行に1つ)
void info(SCRIPT_MODULE_PARAM* param) {
    int paramNum = param->get_param_num();
    const char* path = param->get_param_string(0);
    double bendRange = (paramNum > 1) ? param->get_param_double(1) : 2;
    if (!(bendRange > 0)) bendRange = 2;
    bool estimate = (paramNum > 2) ? param->get_param_boolean(2) : true;

    std::string error;
    auto project = GetProject(path ? path : "", bendRange, estimate, error);
    if (!project) {
        param->push_result_double(0);
        param->push_result_string("");
        param->push_result_string(error.c_str());
        return;
    }
    Opts opts;
    double duration = ProjectDuration(*project, opts);
    std::string trackNames;
    for (size_t i = 0; i < project->tracks.size(); i++) {
        if (i) trackNames += "\n";
        trackNames += std::to_string(i + 1) + ": " + project->tracks[i].name;
    }
    std::string format = project->fmt + (project->variant.empty() ? "" : " (" + project->variant + ")");
    param->push_result_double(duration);
    param->push_result_string(format.c_str());
    param->push_result_string(trackNames.c_str());
}

// ------------------------------------------------------------------ 歌詞表示(テキスト)
// 歌詞ファイルのキャッシュ(更新日時とサイズが同じなら読み直さない)
struct TextFileCacheEntry {
    FILETIME lastWrite{};
    ULONGLONG fileSize = 0;
    std::wstring text;
};

static std::map<std::wstring, TextFileCacheEntry> g_textFileCache; // キー: ファイルのパス

// 歌詞ファイルを読む(UTF-8(BOM の有無どちらも)、BOM つきの UTF-16 LE、それ以外は Shift_JIS)
static bool ReadTextFile(const std::wstring& path, std::wstring& text) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)) return false;
    ULONGLONG fileSize = ((ULONGLONG)attributes.nFileSizeHigh << 32) | attributes.nFileSizeLow;
    if (fileSize > 16 * 1024 * 1024) return false;

    std::lock_guard<std::mutex> lock(g_cacheMutex);
    auto it = g_textFileCache.find(path);
    if (it != g_textFileCache.end() && CompareFileTime(&it->second.lastWrite, &attributes.ftLastWriteTime) == 0 && it->second.fileSize == fileSize) {
        text = it->second.text;
        return true;
    }

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    std::string bytes((size_t)fileSize, '\0');
    DWORD readSize = 0;
    BOOL ok = fileSize == 0 || ReadFile(file, &bytes[0], (DWORD)fileSize, &readSize, nullptr);
    CloseHandle(file);
    if (!ok) return false;
    bytes.resize(readSize);

    std::wstring decoded;
    if (bytes.size() >= 2 && (uint8_t)bytes[0] == 0xFF && (uint8_t)bytes[1] == 0xFE) {
        // UTF-16 LE (BOM つき)
        decoded.assign((const wchar_t*)(bytes.data() + 2), (bytes.size() - 2) / 2);
    } else {
        // UTF-8 として読めなければ Shift_JIS
        size_t offset = (bytes.size() >= 3 && (uint8_t)bytes[0] == 0xEF && (uint8_t)bytes[1] == 0xBB && (uint8_t)bytes[2] == 0xBF) ? 3 : 0;
        const char* body = bytes.data() + offset;
        int bodySize = (int)(bytes.size() - offset);
        bool isUtf8 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, body, bodySize, nullptr, 0) > 0 || bodySize == 0;
        UINT codePage = isUtf8 ? CP_UTF8 : 932;
        int length = MultiByteToWideChar(codePage, 0, body, bodySize, nullptr, 0);
        decoded.resize(length > 0 ? length : 0);
        if (length > 0) MultiByteToWideChar(codePage, 0, body, bodySize, &decoded[0], length);
    }

    if ((int)g_textFileCache.size() > kMaxTextFileCache) g_textFileCache.clear();
    g_textFileCache[path] = { attributes.ftLastWriteTime, fileSize, decoded };
    text = decoded;
    return true;
}

// 歌詞(textIndex 番目の引数、from_file なら歌詞ファイルのパス)と、設定の表(optionIndex 番目の引数)を読む
static bool ReadTextLyricsArgs(SCRIPT_MODULE_PARAM* param, int textIndex, int optionIndex, std::wstring& text, TextLyrOpts& opts) {
    const char* source = param->get_param_string(textIndex);
    bool fromFile = param->get_param_boolean(textIndex + 1);
    text = FromUtf8(source ? source : "");
    if (fromFile) {
        std::wstring body;
        if (text.empty() || !ReadTextFile(text, body)) return false;
        text = body;
    }

    auto getNumber = [&](const char* key) { return param->get_param_table_double(optionIndex, key); };
    opts.align = (int)getNumber("align");
    opts.size = getNumber("size");
    opts.box = param->get_param_table_boolean(optionIndex, "box");
    opts.boxA = getNumber("boxa");
    opts.boxC = (int64_t)std::llround(getNumber("boxc"));
    opts.prev = (int)getNumber("prev");
    opts.next = (int)getNumber("next");
    opts.timing = (int)getNumber("timing");
    const char* font = param->get_param_table_string(optionIndex, "font");
    if (font && *font) opts.font = FromUtf8(font);
    int weight = (int)getNumber("weight");
    if (weight >= 100) opts.weight = weight;
    opts.textC = (int64_t)std::llround(getNumber("textc"));
    opts.otherA = getNumber("othera");
    opts.track = getNumber("track");
    opts.lineGap = getNumber("linegap");
    double textPercent = getNumber("textpct");
    if (textPercent > 0) opts.textPct = textPercent;
    opts.decay = getNumber("decay");
    opts.skipBlank = (int)getNumber("skipblank");
    opts.slide = (int)getNumber("slide");
    opts.slideT = getNumber("slidet");
    opts.since = getNumber("since");
    opts.margin = std::max(0.0, getNumber("margin"));
    opts.onlyCur = param->get_param_table_boolean(optionIndex, "only");
    return true;
}

// Lua関数: textlyricssize(text, from_file, time, index, opts)。歌詞の枠が入る画像の大きさ w, h を返す(何も表示しない時は 1, 1)
void textlyricssize(SCRIPT_MODULE_PARAM* param) {
    if (!RequireParamCount(param, 5, "引数が不足しています (text, from_file, time, index, opts が必要です)")) {
        return;
    }
    std::wstring text;
    TextLyrOpts opts;
    int width = 1;
    int height = 1;
    std::string error;
    if (ReadTextLyricsArgs(param, 0, 4, text, opts)) {
        RenderTextLyrics(text, opts, param->get_param_double(2), param->get_param_int(3), 0, 0, nullptr, error, &width, &height);
    }
    param->push_result_int(width);
    param->push_result_int(height);
}

// Lua関数: textlyrics(data, w, h, text, from_file, time, index, opts)。歌詞表示(テキスト) の枠を画像の中心に描く。戻り値は ok, message
void textlyrics(SCRIPT_MODULE_PARAM* param) {
    if (!RequireParamCount(param, 8, "引数が不足しています (data, w, h, text, from_file, time, index, opts が必要です)")) {
        return;
    }
    auto pixels = (uint8_t*)param->get_param_data(0);
    int width = param->get_param_int(1);
    int height = param->get_param_int(2);
    if (!pixels || width <= 0 || height <= 0) {
        PushFailure(param, "画像のバッファが不正です");
        return;
    }
    std::wstring text;
    TextLyrOpts opts;
    if (!ReadTextLyricsArgs(param, 3, 7, text, opts)) {
        PushFailure(param, "歌詞ファイルが見つかりません");
        return;
    }
    std::string error;
    if (!RenderTextLyrics(text, opts, param->get_param_double(5), param->get_param_int(6), width, height, pixels, error)) {
        PushFailure(param, error);
        return;
    }
    param->push_result_boolean(true);
    param->push_result_string("");
}

// エクスポート
EXTERN_C __declspec(dllexport) void InitializeLogger(LOG_HANDLE* handle) {
    g_logger = handle;
}

EXTERN_C __declspec(dllexport) bool InitializePlugin(DWORD version) {
    return true;
}

EXTERN_C __declspec(dllexport) void UninitializePlugin() {
    ReleaseRenderer();
}

SCRIPT_MODULE_FUNCTION functions[] = {
    { L"render", render },
    { L"textlyrics", textlyrics },
    { L"textlyricssize", textlyricssize },
    { L"info", info },
    { L"lipsync", lipsync },
    { nullptr }
};

SCRIPT_MODULE_TABLE script_module_table = {
    L"Utamite v1.0.0 (based on UtaViewer by ryderflyder, MIT)",
    functions
};

EXTERN_C __declspec(dllexport) SCRIPT_MODULE_TABLE* GetScriptModuleTable(void) {
    return &script_module_table;
}
