// See (¿¿¿) — Eval + Sub Eval: независимый суд спора Стратега и Risk.
// Оценивает ветку сам, без чужих мнений: поиск по первому ходу плюс цена
// конца ветки — это и есть Sub Eval. Принял — ветка живет. Не принял —
// частичная перегенерация с анти-пометками «как не надо»: может оставить
// развитие и перегенерировать только атаку, или наоборот; не спасло обе —
// ветка признается дном (main ее выкинет по score).
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

bool eval_judge(Board& board, Line& line, std::mt19937& rng,
                long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    (void)rng;
    (void)deadline_ms;
    (void)elapsed_ms;
    Color us = board.sideToMove();

    // Sub Eval: две независимые справки о ветке.
    auto judge = [&](int& v) {
        if (line.seq.empty()) { v = -INF; return; }
        const int s1 = move_strength(board, line.seq[0], us, 3);
        line_replay(board, line, static_cast<int>(line.seq.size()));
        const int s2 = pvp_ask(board, us, 2);
        for (int j = static_cast<int>(line.seq.size()) - 1; j >= 0; --j)
            board.unmakeMove(line.seq[j]);
        v = (s1 + s2) / 2;
    };

    int v = 0;
    judge(v);
    line.score = v;
    if (v >= EVAL_MIN) {
        line.disputed = false;  // принят
        return true;
    }

    // Не принят: анти-пометка «как не надо» на первый ход атаковой части.
    std::vector<Note> anti = line.notes;
    for (int i = 0; i < static_cast<int>(line.seq.size()); i += 2) {
        const int tag = (i / 2 < static_cast<int>(line.tags.size()))
                            ? line.tags[i / 2] : SEG_ATTACK;
        if (tag == SEG_ATTACK) {
            Note n;
            n.domain = SEG_ATTACK;
            n.bad    = line.seq[i];
            n.text   = "как не надо";
            anti.push_back(n);
            break;
        }
    }
    line.disputed = false;

    // Частичная перегенерация: атаку переделать, развитие оставить.
    if (pvp_rework_attack(board, line, anti, "Eval")) {
        judge(v);
        line.score = v;
        if (v >= EVAL_MIN) return true;
    }
    // Или наоборот: развитие переделать, битву достроить заново.
    if (pve_rework_dev(board, line, anti, "Eval")) {
        judge(v);
        line.score = v;
        if (v >= EVAL_MIN) return true;
    }

    line.score = v - AUDIT_DISASTER;  // дно: main выкинет по score
    return false;
}

}  // namespace se
