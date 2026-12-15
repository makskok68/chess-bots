// Extra Impossible — PvP, Проверятель: глубокая доводка веток + саб-оценщик юзабельности.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace ei {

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

    // Саб-оценщик PvP: доведённые ветки на юзабельность — позиция после
    // хода и после лучшего ответа противника.
    for (int i = 0; i < n; ++i) {
        board.makeMove(branches[i].m);
        Verdict v1 = audit_position(board, us);
        Verdict v2;
        Movelist rml;
        movegen::legalmoves(rml, board);
        if (!rml.empty()) {
            std::unordered_map<std::uint64_t, int> pth;
            pth.emplace(board.hash(), 1);
            Move reply{};
            int worst = INF;
            bool have = false;
            for (int j = 0; j < rml.size(); ++j) {
                int val = move_strength(board, rml[j], us, 2, pth);
                if (val < worst) { worst = val; reply = rml[j]; have = true; }
            }
            if (have) {
                board.makeMove(reply);
                v2 = audit_position(board, us);
                board.unmakeMove(reply);
            }
        }
        board.unmakeMove(branches[i].m);
        branches[i].score -= audit_penalty(v1) + audit_penalty(v2);
    }
}

}  // namespace ei
