// See (¿¿¿) — Strategy: приёмка готовой ветки НАД конвейером. Оценивает
// весь продукт сразу — и развитие, и битву: вердикты по позициям после
// каждого нашего хода плюс цена конца ветки через Eval-модуль. Его
// Саб-оценщик: приёмка ниже пола — конкретные слабые места на доработку
// тому домену, где слабее (одна доработка на станцию).
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

// Директива Стратега: как делить бюджет ветки (10 ply) между фундаментом
// развития (PvE) и боем (PvP). Смотрит на дефицит развития и спящего
// короля: фигуры дома — фундаменту больше, всё развито — бюджет бою.
Directive strategy_directive(const Board& board, Color us) {
    const int deficit = undeveloped_units(board, us);
    const Square ksq = board.kingSq(us);
    const int home = (us == Color::WHITE) ? 0 : 7;
    int urge = 0;
    if (deficit >= 3) ++urge;   // половина двора дома
    if (deficit >= 5) ++urge;   // весь двор дома
    // король спит на e-файле в молодой партии — рокировка не обсуждается
    if (static_cast<int>(ksq.file()) == 4 &&
        static_cast<int>(ksq.rank()) == home &&
        board.fullMoveNumber() <= OPENING_MAX_MOVE) ++urge;
    const int max_urge = (PVE_PLIES_MAX - PVE_PLIES_MIN) / 2;
    Directive d;
    d.pve = PVE_PLIES_MIN + 2 * std::min(urge, max_urge);
    d.pvp = LINE_TOTAL_PLIES - d.pve;
    return d;
}

void strategy_review(Board& board, std::vector<Line>& lines,
                     long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();

    for (Line& line : lines) {
        if (elapsed_ms() > deadline_ms) break;
        if (line.seq.empty()) continue;

        // Приёмка по сегментам: вердикты после каждого нашего хода копятся
        // по доменам — где слабее, туда и доработка.
        Verdict dev_v{}, atk_v{};
        Move worst_dev{}, worst_atk{};
        int worst_dev_p = -1, worst_atk_p = -1;
        for (int i = 0; i < static_cast<int>(line.seq.size()); i += 2) {
            const int upto = std::min(i + 1, static_cast<int>(line.seq.size()));
            line_replay(board, line, upto);
            const Verdict v = audit_position(board, us);
            const int p = audit_penalty_full(v);
            const int tag = (i / 2 < static_cast<int>(line.tags.size()))
                                ? line.tags[i / 2] : SEG_ATTACK;
            if (tag == SEG_DEV) {
                dev_v.disasters += v.disasters;
                dev_v.bads += v.bads;
                dev_v.reinforcements += v.reinforcements;
                dev_v.dev_gaps += v.dev_gaps;
                dev_v.pawn_gaps += v.pawn_gaps;
                dev_v.king_home += v.king_home;
                if (p > worst_dev_p) { worst_dev_p = p; worst_dev = line.seq[i]; }
            } else {
                atk_v.disasters += v.disasters;
                atk_v.bads += v.bads;
                atk_v.reinforcements += v.reinforcements;
                atk_v.dev_gaps += v.dev_gaps;
                atk_v.pawn_gaps += v.pawn_gaps;
                atk_v.king_home += v.king_home;
                if (p > worst_atk_p) { worst_atk_p = p; worst_atk = line.seq[i]; }
            }
            for (int j = upto - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
        }

        // Приёмка — полным взглядом: тактика + развитие + структура пешек.
        const int dev_p = audit_penalty_full(dev_v);
        const int atk_p = audit_penalty_full(atk_v);
        const int weak = dev_p + atk_p;
        int score = line_final_eval(board, line, us) - weak / 2;

        // Саб Strategy: приёмка ниже пола — слабое место на доработку.
        if (score < STRAT_MIN) {
            Note n;
            const bool by_atk = atk_p >= dev_p;
            n.domain = by_atk ? SEG_ATTACK : SEG_DEV;
            n.bad    = by_atk ? worst_atk : worst_dev;
            n.text   = "слабое место ветки";
            line.notes.push_back(n);
            const bool fixed = by_atk ? pvp_rework_attack(board, line, line.notes, "Strat")
                                      : pve_rework_dev(board, line, line.notes, "Strat");
            if (fixed) score = line_final_eval(board, line, us) - weak / 4;
        }
        // Зелёный момент: ветка принята хорошо — её ключевой ход
        // (первая атака, иначе первый ход развития) в панотеку.
        if (score >= STRAT_GREEN) {
            int at = -1;
            for (int i = 0; i < static_cast<int>(line.tags.size()); ++i)
                if (line.tags[i] == SEG_ATTACK) { at = i; break; }
            const int ply = (at >= 0) ? 2 * at : 0;
            green_push(line, line.seq[ply], (at >= 0) ? SEG_ATTACK : SEG_DEV);
        }
        line.score = score;
    }

    std::stable_sort(lines.begin(), lines.end(),
                     [](const Line& a, const Line& b) { return a.score > b.score; });
}

}  // namespace se
