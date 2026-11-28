// Utamite - 歌詞を音素の区間にする(PSDToolKit連携の口パク用)
#pragma once
#include "model.h"
#include <string>
#include <vector>

namespace uv {

struct LipSeg { double t0, t1; std::string ph; };
// トラックの音素の区間(.lab ファイルと同じ形)。各モーラの頭に子音(最大 cons 秒)、その後に母音。
// 伸ばし棒(ー)は直前の母音のまま。歌っていない所は pau
// lipClose: ま行・ば行・ぱ行の頭で口を閉じる(N)長さ
// closeMode: 0 = デフォルト / 1 = ノート毎に口を閉じる / 2 = 別母音毎に口を閉じる / 3 = 同母音別子音毎に口を閉じる
// plosive: ま行・ば行・ぱ行の前に口を閉じる
// closeAt: 0 = 前の発音の最後で閉じる / 1 = 次の発音の頭で閉じる
std::vector<LipSeg> LipSegments(const Track& tr, double cons, double lipClose, int closeMode, bool plosive, int closeAt);
// 音素ごとの口の開き(a = 1 … u = 0.5、子音と pau は 0)
double MouthOpenness(const std::string& ph);

} // namespace uv
