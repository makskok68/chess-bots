// See (¿¿¿) — Risk: сканирует уже готовые ветки на рискованные места —
// что повиснет у нас вдоль линии и не матует ли противник в конце.
// Выгоду не дублирует: она уже в score веток через Eval-модуль. Саб Risk:
// прямо очень плохо — возврат стратегу с пометками что не так; после
// доработки всё ещё плохо (или стратег ветку не отдал) — согласия нет,
// спор идёт в Eval (line.disputed).
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

namespace {

// Сколько нашего материала висит без единого защитника в текущей позиции.
int hanging_value(const Board& board, Color us) {
    Color them = opposite(us);
    int risk = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != us) continue;
        if (p.type() == PieceType::KING) continue;
        if (!get_attackers(board, them, sq)) continue;
        if (get_attackers(board, us, sq).count() == 0) risk += piece_value(p.type());
    }
    return risk;
}

// Скан ветки: худший висяк вдоль линии и матует ли противник в конце.
int scan_risk(Board& board, const Line& line, Color us, bool& mate_threat) {
    int worst = 0;
    mate_threat = false;
    for (int i = 0; i < static_cast<int>(line.seq.size()); ++i) {
        line_replay(board, line, i + 1);
        worst = std::max(worst, hanging_value(board, us));
        if (i % 2 == 1 && board.inCheck()) {
            Movelist ml;
            movegen::legalmoves(ml, board);
            if (ml.empty()) mate_threat = true;  // конец ветки — наш мат
        }
        for (int j = i; j >= 0; --j) board.unmakeMove(line.seq[j]);
    }
    return worst;
}

}  // namespace

void risk_review(Board& board, std::vector<Line>& lines, std::mt19937& rng,
                 long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    (void)rng;
    Color us = board.sideToMove();

    for (Line& line : lines) {
        if (elapsed_ms() > deadline_ms) break;
        if (line.seq.empty()) continue;

        bool mate_threat = false;
        const int risk = scan_risk(board, line, us, mate_threat);
        line.score -= risk / HANG_W;

        // Саб Risk: прямо очень плохо — возврат стратегу с пометками.
        if (!mate_threat && risk < RISK_HARD) continue;

        // Ход-виновник: наш ход пары, после которой висяк максимален.
        Note n;
        int worst_ply = 0, worst_val = -1;
        for (int i = 0; i < static_cast<int>(line.seq.size()); ++i) {
            line_replay(board, line, i + 1);
            const int hr = hanging_value(board, us);
            for (int j = i; j >= 0; --j) board.unmakeMove(line.seq[j]);
            if (hr > worst_val) { worst_val = hr; worst_ply = 2 * (i / 2); }
        }
        n.domain = (worst_ply / 2 < static_cast<int>(line.tags.size()))
                       ? line.tags[worst_ply / 2] : SEG_ATTACK;
        n.bad    = line.seq[worst_ply];
        n.text   = mate_threat ? "ветка ведет под мат" : "рискованное место";
        line.notes.push_back(n);

        const bool fixed = (n.domain == SEG_ATTACK)
                               ? pvp_rework_attack(board, line, line.notes)
                               : pve_rework_dev(board, line, line.notes);
        if (fixed) {
            bool mate2 = false;
            const int risk2 = scan_risk(board, line, us, mate2);
            if (mate2 || risk2 >= RISK_HARD) {
                line.disputed = true;  // доработка не спасла — согласия нет
            } else {
                line.score -= risk2 / HANG_W;
            }
        } else {
            line.disputed = true;  // стратег ветку не отдал — суд у Eval
        }
    }
}

}  // namespace se
