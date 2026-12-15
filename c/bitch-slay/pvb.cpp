// Bitch Slay — PvB, Избиратель: перепроверка ветки полным поиском.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace bs {

bool pvb_verify(Board& board, Move chosen, long long movetime_ms,
                const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    // --- PvB, Избиратель: не верит некешированной ветке на слово,
    // перепроверяет её полноценным поиском по всем ходам позиции ---
    const int verify_depth = (movetime_ms >= 1500) ? 5 : 3;
    std::unordered_map<std::uint64_t, int> vpath;
    vpath.emplace(board.hash(), 1);
    const int chosen_v = move_strength(board, chosen, us, verify_depth, vpath);
    // Ветка конкурирует сама с собой: пустой пул альтернатив (всё вырезано
    // риском или тайм-аут до первой оценки) не должен проходить проверку
    // через -INF - chosen_v <= PLAN_TOLERANCE.
    int best_v = chosen_v;
    for (int i = 0; i < ml.size(); ++i) {
        if (score_risk(board, ml[i]) > RISK_CAP) continue;
        best_v = std::max(best_v, move_strength(board, ml[i], us, verify_depth, vpath));
        if (elapsed_ms() > movetime_ms * 2 / 3) break;
    }
    return best_v - chosen_v <= PLAN_TOLERANCE;  // false: ветка не тянет — пул отвергнут
}

}  // namespace bs
