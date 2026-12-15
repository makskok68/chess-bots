// Extra Impossible — PvE, Построитель: развивающие ветки + саб-оценщик разметки.
#include <algorithm>

#include "core.hpp"

namespace ei {

bool pve_build(Board& board, std::unordered_map<std::uint64_t, int>& path,
               std::vector<Branch>& branches) {
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    // --- Алгоритм 1, Построитель: 6 веток из развивающих ходов ---
    // Глубина 4 ply от корня для обоих цветов: линия всегда кончается
    // ходом противника (за белых б-ч-б-ч, за чёрных ч-б-ч-б; полная линия
    // за чёрных — 5 ply в счёте игры, вместе с уже сыгранным ходом белых).

    std::vector<std::pair<Move, int>> cands;  // ход, сырой риск
    for (int i = 0; i < ml.size(); ++i) {
        if (!is_developing(board, ml[i], us)) continue;
        int r = score_risk(board, ml[i]);
        if (r <= RISK_CAP) cands.emplace_back(ml[i], r);
    }
    if (cands.size() < 2) return false;  // развивать нечего — работает второй алгоритм

    branches.reserve(cands.size());
    for (const auto& [m, r] : cands)
        branches.push_back({m, r,
                            move_strength(board, m, us, PVE_DEPTH, path) - r / RISK_PENALTY});

    // Саб-оценщик PvE: где хуйня, где пиздец, что подкрепить —
    // переделываем раскладку до отбора шестёрки.
    for (auto& br : branches) {
        board.makeMove(br.m);
        Verdict v = audit_position(board, us);
        board.unmakeMove(br.m);
        br.score -= audit_penalty(v);
    }

    std::stable_sort(branches.begin(), branches.end(),
                     [](const Branch& a, const Branch& b) { return a.score > b.score; });
    if (static_cast<int>(branches.size()) > DEV_BRANCH)
        branches.erase(branches.begin() + DEV_BRANCH, branches.end());

    return true;
}

}  // namespace ei
