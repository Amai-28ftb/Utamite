// Utamite - 歌詞を音素の区間にする(PSDToolKit連携の口パク用)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include "lipsync.h"
#include "render.h"

namespace uv {

// 小さいかな(ゃ ゅ ょ ぁ など)か
static bool IsSmallKana(wchar_t c) { return wcschr(L"ゃゅょぁぃぅぇぉゎ", c) != nullptr; }
// 伸ばしの記号(ー - ~ 〜 +)か
static bool IsLongMark(wchar_t c) { return c == L'ー' || c == L'-' || c == L'~' || c == L'〜' || c == L'+'; }
// トラックの歌詞を、口パク用の音素の区間(.lab と同じ形)にする
std::vector<LipSeg> LipSegments(const Track& tr, double cons, double lipClose, int closeMode, bool plosive, int closeAt) {
    std::vector<LipSeg> segs;
    std::string prevV = "a";
    auto vowelOfSV = [](const std::string& t) -> std::string { // SV / VOCALOID の音素 -> a i u e o
        if (t.empty()) return "";
        std::string s; for (char c : t) s += (char)tolower((unsigned char)c);
        static const char* A[] = { "aa", "ae", "ah", "ax", "ay", "aw" }; for (auto a : A) if (s.rfind(a, 0) == 0) return "a";
        if (s.rfind("ih", 0) == 0 || s.rfind("iy", 0) == 0) return "i";
        if (s.rfind("uh", 0) == 0 || s.rfind("uw", 0) == 0) return "u";
        if (s.rfind("eh", 0) == 0 || s.rfind("ey", 0) == 0 || s.rfind("er", 0) == 0) return "e";
        if (s.rfind("ao", 0) == 0 || s.rfind("ow", 0) == 0 || s.rfind("oy", 0) == 0) return "o";
        if (s.size() == 1 && strchr("aiueo", s[0])) return s;
        if (s == "n" || s == "N") return "N";
        return "";
    };
    bool hasPrev = false, prevWasVowel = false; double prevEnd = 0; std::string prevVowel, prevCons; // 直前の発音
    for (auto& n : tr.notes) {
        if (n.rest) continue;
        std::wstring ly = FromUtf8(n.hasU ? n.uk.t : n.lyric);
        if (n.hasU && (n.uk.k == "hold" || n.uk.k == "conn")) ly = L"ー"; // UTAU の伸ばし / つなぎ
        for (auto& c : ly) if (c >= 0x30A1 && c <= 0x30F6) c = (wchar_t)(c - 0x60); // カタカナ -> ひらがな
        // モーラ: (子音, 母音) の組
        std::vector<std::pair<std::string, std::string>> mo;
        bool kana = false; for (auto c : ly) if ((c >= 0x3041 && c <= 0x3096) || IsLongMark(c)) kana = true;
        if (kana) {
            std::vector<std::wstring> ms;
            for (auto c : ly) {
                if (IsSmallKana(c) && !ms.empty()) ms.back() += c;
                else if ((c >= 0x3041 && c <= 0x3096) || IsLongMark(c)) ms.push_back(std::wstring(1, c));
            }
            for (auto& m : ms) {
                if (IsLongMark(m[0])) { mo.push_back({ "\x01", prevV }); continue; }  // 伸ばし棒: 直前の母音("\x01" は伸ばしの印)
                if (m == L"っ") { mo.push_back({ "", "cl" }); continue; }
                if (m == L"ん") { mo.push_back({ "", "N" }); continue; }
                std::string r = ToUtf8(ToRomaji(m)); size_t v = r.find_last_of("aiueo");
                if (v == std::string::npos) { mo.push_back({ "", "N" }); continue; }
                size_t v0 = v; while (v0 > 0 && strchr("aiueo", r[v0 - 1])) v0--;
                std::string vw(1, r[v]); prevV = vw;
                mo.push_back({ r.substr(0, v0), vw });
            }
        } else if (!n.phon.empty()) {
            // PF の音素: 最初の母音より前が子音、その後が母音
            std::string c, vw; std::string s = n.phon, tok;
            std::vector<std::string> toks; for (char ch : s + " ") { if (ch == ' ') { if (!tok.empty()) toks.push_back(tok); tok.clear(); } else tok += ch; }
            for (auto& t : toks) { std::string v = vowelOfSV(t); if (!v.empty() && v != "N") { vw = v; break; } c += t; }
            if (vw.empty()) vw = "N"; else prevV = vw;
            mo.push_back({ c, vw });
        } else {
            // それ以外(英語など): 最初の母音の文字
            std::string s = ToUtf8(ly); std::string low; for (char ch : s) low += (char)tolower((unsigned char)ch);
            size_t v = low.find_first_of("aiueo");
            if (v == std::string::npos) mo.push_back({ "", low.empty() ? prevV : "N" });
            else { std::string vw(1, low[v]); prevV = vw; mo.push_back({ low.substr(0, v), vw }); }
        }
        if (mo.empty()) continue;
        double d = (n.t1 - n.t0) / mo.size();
        for (size_t k = 0; k < mo.size(); k++) {
            double a = n.t0 + d * k, b = a + d;
            auto& m = mo[k];
            bool longSound = m.first == "\x01";
            if (longSound) m.first.clear();
            bool vowel = m.second.size() == 1 && strchr("aiueo", m.second[0]);
            // ま行・ば行・ぱ行(みゃ・びゃ・ぴゃ も)は母音の前で唇を閉じるので、閉じた口(ん)にする
            char c0 = m.first.empty() ? 0 : (char)tolower((unsigned char)m.first[0]);
            bool lips = plosive && (c0 == 'm' || c0 == 'b' || c0 == 'p') && vowel;
            // 続けて歌う発音の間で口を閉じる(休みの後は閉じない)
            bool joined = hasPrev && a - prevEnd < 0.05, closeHere = false;
            if (joined && vowel && !longSound && prevWasVowel) {
                if (closeMode == 1) closeHere = k == 0;                                              // ノート毎
                else if (closeMode == 2) closeHere = m.second != prevVowel;                          // 別母音毎
                else if (closeMode == 3) closeHere = m.second == prevVowel && m.first != prevCons;   // 同母音別子音毎
            }
            hasPrev = true; prevEnd = b; prevWasVowel = vowel; if (vowel) { prevVowel = m.second; prevCons = m.first; }
            if ((lips || closeHere) && lipClose > 0) {
                double c = std::min(lipClose, d * 0.5);
                bool placed = false;
                if (closeAt == 0) {
                    // 前の発音の最後で閉じる: 前の発音を短くする(このノートの前が無音ならそこを使う)
                    if (!segs.empty() && std::abs(segs.back().t1 - a) < 1e-6) {
                        LipSeg& pv = segs.back();
                        double cp = std::min(c, (pv.t1 - pv.t0) * 0.5);
                        if (cp > 0.005) { pv.t1 -= cp; segs.push_back({ a - cp, a, "N" }); placed = true; }
                    } else if (segs.empty() || segs.back().t1 <= a - c) {
                        segs.push_back({ a - c, a, "N" }); placed = true;
                    }
                }
                if (!placed) { segs.push_back({ a, a + c, "N" }); a += c; } // この発音の頭で閉じる
            } else if (!m.first.empty() && m.second != "cl" && m.second != "N" && cons > 0) {
                double c = std::min(cons, d * 0.4);
                segs.push_back({ a, a + c, m.first }); a += c;
            }
            segs.push_back({ a, b, m.second });
        }
    }
    // 歌っている所の間の休み
    std::vector<LipSeg> out; double t = 0;
    for (auto& s : segs) {
        if (s.t0 > t + 1e-4) out.push_back({ t, s.t0, "pau" });
        double a = std::max(s.t0, t); if (s.t1 > a) out.push_back({ a, s.t1, s.ph });
        t = std::max(t, s.t1);
    }
    out.push_back({ t, t + 3600, "pau" });
    return out;
}
// 音素ごとの口の開き(a = 1 … u = 0.5、子音と pau は 0)
double MouthOpenness(const std::string& ph) {
    if (ph == "a") return 1; if (ph == "o") return 0.85; if (ph == "e") return 0.75; if (ph == "i") return 0.55; if (ph == "u") return 0.5;
    return 0;
}

} // namespace uv
