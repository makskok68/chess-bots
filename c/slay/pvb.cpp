// Slay — PvB, Избиратель: перепроверка ветки + сборка и кеш плана (ветка EI).
#include <algorithm>
#include <chrono>
#include <functional>

#include "core.hpp"

namespace slay {

bool pvb_verify(Board& board, Move chosen, long long movetime_ms,
                const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    const int verify_depth = (movetime_ms >= 1500) ? 5 : 3;
    std::unordered_map<std::uint64_t, int> vpath;
    vpath.emplace(board.hash(), 1);
    const int chosen_v = move_strength(board, chosen, us, verify_depth, vpath);
    int best_v = chosen_v;  // ветка конкурирует сама с собой: пустой пул альтернатив не проходит проверку через -INF
    for (int i = 0; i < ml.size(); ++i) {
        if (score_risk(board, ml[i]) > RISK_CAP) continue;
        best_v = std::max(best_v, move_strength(board, ml[i], us, verify_depth, vpath));
        if (elapsed_ms() > movetime_ms * 2 / 3) break;
    }
    if (best_v - chosen_v > PLAN_TOLERANCE) return false;  // ветка не тянет — план отвергнут
    return true;
}

Plan build_plan(Board& board, long long movetime_ms) {
    Plan plan;
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - t0)
            .count();
    };

    Color us = board.sideToMove();

    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return plan;

    std::unordered_map<std::uint64_t, int> path;
    path.emplace(board.hash(), 1);
    std::vector<Branch> branches;
    if (!pve_build(board, path, branches)) return plan;  // развивать нечего

    pvp_deepen(board, path, branches, movetime_ms, elapsed_ms);

    const int n = std::min<int>(DEV_FINAL, static_cast<int>(branches.size()));
    Move chosen = branches[0].m;
    int chosen_score = branches[0].score;
    for (int i = 1; i < n; ++i) {
        if (branches[i].score > chosen_score) {
            chosen_score = branches[i].score;
            chosen = branches[i].m;
        }
    }

    // Саб-оценщик PvP: начальная позиция неюзабельна — переделываем
    // (план не строится, играет полноценный поиск).
    if (chosen_score < USABLE_MIN) return plan;

    // --- Алгоритм 3, Избиратель: не верит некешированной ветке на слово,
    // перепроверяет её полноценным поиском по всем ходам позиции ---
    if (!pvb_verify(board, chosen, movetime_ms, elapsed_ms)) return plan;

    // --- Кеш плана: линия из shallow-ответов противника и наших ходов ---
    plan.valid = true;
    plan.first = uci::moveToUci(chosen);
    plan.next.emplace(board.hash(), plan.first);

    Board b2 = board;
    b2.makeMove(chosen);
    for (int step = 0; step < PLAN_PLIES / 2; ++step) {
        if (!in_development(b2, us)) break;

        Movelist rml;
        movegen::legalmoves(rml, b2);
        if (rml.empty()) break;
        std::unordered_map<std::uint64_t, int> pth;
        pth.emplace(b2.hash(), 1);
        Move reply{};
        int worst = INF;
        bool have = false;
        for (int i = 0; i < rml.size(); ++i) {
            int v = move_strength(b2, rml[i], us, 2, pth);
            if (v < worst) { worst = v; reply = rml[i]; have = true; }
        }
        if (!have) break;
        b2.makeMove(reply);
        if (!in_development(b2, us)) break;

        Movelist oml;
        movegen::legalmoves(oml, b2);
        if (oml.empty()) break;
        std::unordered_map<std::uint64_t, int> pth2;
        pth2.emplace(b2.hash(), 1);
        Move ours{};
        int best_ours = -INF;
        bool found = false;
        for (int i = 0; i < oml.size(); ++i) {
            if (!is_developing(b2, oml[i], us)) continue;
            int r = score_risk(b2, oml[i]);
            if (r > RISK_CAP) continue;
            int v = move_strength(b2, oml[i], us, 2, pth2) - r / RISK_PENALTY;
            if (v > best_ours) { best_ours = v; ours = oml[i]; found = true; }
        }
        if (!found) break;  // развивать больше нечего — план закрыт
        plan.next.emplace(b2.hash(), uci::moveToUci(ours));
        b2.makeMove(ours);
    }
    return plan;

}

}  // namespace slay
