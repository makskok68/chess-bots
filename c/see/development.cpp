// See (¿¿¿) — Развитие: пока партия молодая и есть недоразвитые единицы,
// именно оно ведёт партию. Его саб-оценщик на каждом кандидате спрашивает
// у Саб-оценщика PvP «насколько хороша позиция» — провал ниже DEV_ASK_FLOOR
// означает, что ход развивает фигуру, но позорит позицию.
#include <algorithm>

#include "core.hpp"

namespace se {

bool dev_build(Board& board, std::vector<Branch>& branches) {
    Color us = board.sideToMove();
    if (!in_development(board, us)) return false;

    const int units_before = undeveloped_units(board, us);
    Movelist ml;
    movegen::legalmoves(ml, board);

    std::vector<std::pair<Move, int>> cands;  // ход, сырой риск
    for (int i = 0; i < ml.size(); ++i) {
        if (!is_developing(board, ml[i], us)) continue;
        int r = score_risk(board, ml[i]);
        if (r <= RISK_CAP) cands.emplace_back(ml[i], r);
    }
    if (static_cast<int>(cands.size()) < DEV_MIN_BRANCH) return false;

    branches.reserve(cands.size());
    for (const auto& [m, r] : cands) {
        int score = move_strength(board, m, us, PVE_DEPTH) - r / RISK_PENALTY;

        std::string u = uci::moveToUci(m);
        if (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8")
            score += DEV_CASTLE_BONUS;

        // Прогресс: сколько единиц недоразвития ход снимает с повестки.
        board.makeMove(m);
        int progress = units_before - undeveloped_units(board, us);
        if (progress > 0) score += progress * DEV_PROGRESS_W;

        // Саб-оценщик развития: спрашивает у Саб-оценщика PvP, насколько
        // хороша позиция после хода. Провал — штраф,development не оправдание.
        int asked = pvp_ask(board, us, 2);
        if (asked < DEV_ASK_FLOOR) score -= (DEV_ASK_FLOOR - asked) * 2;
        board.unmakeMove(m);

        branches.push_back({m, r, score});
    }

    std::stable_sort(branches.begin(), branches.end(),
                     [](const Branch& a, const Branch& b) { return a.score > b.score; });
    if (static_cast<int>(branches.size()) > BRANCH)
        branches.erase(branches.begin() + BRANCH, branches.end());

    return true;
}

}  // namespace se
