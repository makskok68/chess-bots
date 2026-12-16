// See (¿¿¿) — Стратег/PvE, Построитель: собирает ветки-кандидаты из
// рисково-допустимых ходов, первая прикидка 4 ply. Доводит их Стратег PvP.
#include <algorithm>

#include "core.hpp"

namespace se {

bool pve_build(Board& board, std::vector<Branch>& branches) {
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    std::vector<std::pair<Move, int>> cands;  // ход, сырой риск
    for (int i = 0; i < ml.size(); ++i) {
        int r = score_risk(board, ml[i]);
        if (r <= RISK_CAP) cands.emplace_back(ml[i], r);
    }
    if (cands.empty()) return false;  // всё вне риск-потолка — пасует обычному поиску

    branches.reserve(cands.size());
    for (const auto& [m, r] : cands)
        branches.push_back({m, r,
                            move_strength(board, m, us, PVE_DEPTH) - r / RISK_PENALTY});

    std::stable_sort(branches.begin(), branches.end(),
                     [](const Branch& a, const Branch& b) { return a.score > b.score; });
    if (static_cast<int>(branches.size()) > BRANCH)
        branches.erase(branches.begin() + BRANCH, branches.end());

    return true;
}

}  // namespace se
