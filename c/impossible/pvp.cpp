// Impossible — PvP, Проверятель: глубокая доводка веток.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace imp {

void pvp_deepen(Board& board, std::unordered_map<std::uint64_t, int>& path,
                std::vector<Branch>& branches, long long movetime_ms,
                const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();

    // --- Алгоритм 2, Проверятель: лучшие 3 ветки углубляются ещё на
    // столько же ply (итого 8), итеративно, с защитой по времени ---
    const int n = std::min<int>(DEV_FINAL, static_cast<int>(branches.size()));
    for (int i = 0; i < n; ++i) {
        for (int d = PVE_DEPTH + 1; d <= 2 * PVE_DEPTH; ++d) {
            branches[i].score =
                move_strength(board, branches[i].m, us, d, path) - branches[i].risk / RISK_PENALTY;
            if (elapsed_ms() > movetime_ms / 3) break;
        }
        if (elapsed_ms() > movetime_ms / 2) break;
    }
}

}  // namespace imp
