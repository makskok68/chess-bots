// See (¿¿¿) — Стратег/PvP, Проверятель: доводит ветки Стратега полным
// поиском до DEPTH, eval на этом этапе весит x1.5, шахи — вдвое. Потом
// Саб-оценщик PvP проверяет каждую ветку: дурит — в мусор.
#include <algorithm>
#include <chrono>
#include <functional>

#include "core.hpp"

namespace se {

void pvp_deepen(Board& board, std::vector<Branch>& branches, long long movetime_ms,
                const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();

    // Повышенный eval: доведённые ветки пересчитываются с весом PVP_EVAL_W,
    // шахи в стратегии PvP удваиваются (PVP_CHECK_W).
    const int n = std::min<int>(PVP_FINAL, static_cast<int>(branches.size()));
    for (int i = 0; i < n; ++i) {
        for (int d = PVE_DEPTH + 1; d <= PVE_DEPTH + PVP_EXTRA_PLIES; ++d) {
            branches[i].score =
                (move_strength(board, branches[i].m, us, d) * PVP_EVAL_W) / 100
                + strategy_bonus(board, branches[i].m, PVP_CHECK_W)
                - branches[i].risk / RISK_PENALTY;
            if (elapsed_ms() > movetime_ms / 3) break;
        }
        if (elapsed_ms() > movetime_ms / 2) break;
    }

    // Саб-оценщик PvP: ветка, которая дурит (фигуры без защиты, дно после
    // лучшего ответа противника), выкидывается из набора Стратега.
    std::vector<Branch> kept;
    kept.reserve(n);
    for (int i = 0; i < static_cast<int>(branches.size()); ++i) {
        if (i < n && !pvp_usable(board, branches[i].m, us)) continue;
        kept.push_back(branches[i]);
        if (static_cast<int>(kept.size()) >= BRANCH) break;
    }
    branches = std::move(kept);
}

}  // namespace se
