// See (¿¿¿) — PvP, Атакующий: достраивает готовые ветки PvE стратегией
// атаки (+2 ply: наше взятие/шах и ответ противника), eval на его этапе
// весит x1.5, шах x2. Его Саб-оценщик проверяет достройку: дурит — PvP
// переделывает только атаковую часть, развитие не трогает.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

namespace {

// Достраивает линию атакой с позиции её конца (board уже на конце line.seq).
// Перебирает лучшую атаку и тихий план; Саб-оценщик: дурь выкидывает.
// Успех — ходы дописаны в line (наш + ответ), score пересчитан с весом x1.5.
// Доску отматывает в любом случае.
bool extend_attack(Board& board, Line& line, Color us, const std::vector<Note>& anti) {
    std::vector<Move> tries;
    const Move atk = best_attack(board, us);
    if (atk != Move{}) tries.push_back(atk);
    const Move quiet = best_reply(board, us);
    if (quiet != Move{} && quiet != atk) tries.push_back(quiet);

    for (const Move m : tries) {
        if (is_forbidden(anti, SEG_ATTACK, m)) continue;
        const int bonus = strategy_bonus(board, m, PVP_CHECK_W);
        board.makeMove(m);
        bool ok = audit_penalty(audit_position(board, us)) < AUDIT_DISASTER;
        Move r{};
        if (ok) {
            r = best_reply(board, us);
            if (r != Move{}) {
                board.makeMove(r);
                const int asked = pvp_ask(board, us, 2);
                board.unmakeMove(r);
                if (asked < USABLE_MIN) ok = false;  // после лучшего ответа — дно
            }
            // r == Move{}: ветка кончается матом/патом — Саб PvP только за
        }
        board.unmakeMove(m);
        if (!ok) continue;

        line.seq.push_back(m);
        line.tags.push_back(SEG_ATTACK);
        if (r != Move{}) line.seq.push_back(r);
        // цена конца линии: достройка применяется к текущей позиции
        // (line_final_eval здесь нельзя — доска не в начале линии)
        board.makeMove(m);
        if (r != Move{}) board.makeMove(r);
        int final = eval_module(board, us);
        if (board.inCheck()) {
            Movelist eml;
            movegen::legalmoves(eml, board);
            if (eml.empty()) final = MATE_SCORE;
        }
        if (r != Move{}) board.unmakeMove(r);
        board.unmakeMove(m);
        line.score = (final * PVP_EVAL_W) / 100 + bonus;
        return true;
    }
    return false;
}

}  // namespace

void pvp_extend(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
                long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();
    const int n = std::min<int>(PVP_FINAL, static_cast<int>(lines.size()));
    for (int i = 0; i < n; ++i) {
        if (elapsed_ms() > deadline_ms) break;
        Line& line = lines[i];
        const int n_seq = static_cast<int>(line.seq.size());
        line_replay(board, line, n_seq);
        extend_attack(board, line, us, anti);
        for (int j = n_seq - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
    }
}

// Переделка только PvP-части (зовут PvE/Strategy/Risk/Eval): линия
// укорачивается до первой атаки, битва достраивается заново с учётом
// анти-пометок и накопленных заметок ветки.
bool pvp_rework_attack(Board& board, Line& line, const std::vector<Note>& anti) {
    Color us = board.sideToMove();
    int at = -1;
    for (int i = 0; i < static_cast<int>(line.tags.size()); ++i)
        if (line.tags[i] == SEG_ATTACK) { at = i; break; }
    if (at == -1) return false;  // атаковой части нет — переделывать нечего

    const int keep = 2 * at;  // первая атака — seq[2*at]
    line_replay(board, line, keep);
    line.seq.resize(keep);
    line.tags.resize(at);

    std::vector<Note> anti2 = anti;
    anti2.insert(anti2.end(), line.notes.begin(), line.notes.end());

    const bool ok = extend_attack(board, line, us, anti2);
    for (int j = keep - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
    if (!ok) line.score = line_final_eval(board, line, us);  // остаётся голое развитие
    return ok;
}

}  // namespace se
