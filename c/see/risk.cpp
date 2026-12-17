// See (¿¿¿) — Risk: динамичный скан готовых веток.
// Никаких расплывчатых сигналов: каждому НАШЕМУ ходу ветки — точечный
// минус за риск, оставленный на доске, каждой ветке — минус на сумму
// точечных. Математика обмена, а не «есть защитник — значит безопасно»:
// ферзь под конём стоит ~580 даже если рядом пешка. Каждое рискованное
// место — отдельная пометка «как не надо» с ходом-виновником; Саб Risk
// отдаёт всё стратегу на доработку и пересканирует ветку; всё ещё плохо
// (или стратег ветку не отдал) — согласия нет, спор идёт в Eval.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

// Риск позиции в сотых: то, что соперник заберёт уже следующим ходом.
// Фигура без защитников — её полная цена; самый дешёвый атакующий дешевле
// жертвы — разница цен (это и есть проигранный размен); атакующих больше,
// чем защитников, — надбавка за осаду.
int standing_risk(const Board& board, Color us) {
    Color them = opposite(us);
    int risk = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != us) continue;
        if (p.type() == PieceType::KING) continue;
        Bitboard att = get_attackers(board, them, sq);
        if (!att) continue;
        const int val = piece_value(p.type());
        Bitboard def = get_attackers(board, us, sq);
        if (def.count() == 0) {
            risk += val;
            continue;
        }
        int att_min = 1 << 30;
        int att_cnt = 0;
        Bitboard bb = att;
        while (bb) {
            Square s(bb.pop());
            Piece ap = board.at(s);
            if (ap.type() != PieceType::NONE) {
                att_min = std::min(att_min, piece_value(ap.type()));
                ++att_cnt;
            }
        }
        if (att_min < val) risk += val - att_min;
        const int siege = att_cnt - static_cast<int>(def.count());
        if (siege > 0) risk += AUDIT_REINF * siege;
    }
    return risk;
}

namespace {

// Скан ветки: точечный риск после каждого ответа противника ложится на
// наш предыдущий ход (это он его допустил/проигнорировал), плюс риск
// листа — что соперник заберёт сразу после ветки — на всю ветку.
int scan_risk(Board& board, Line& line, Color us, bool& mate_threat) {
    const int n = static_cast<int>(line.seq.size());
    line.ply_risk.assign(n, 0);
    int total = 0;
    mate_threat = false;
    for (int i = 0; i < n; ++i) {
        line_replay(board, line, i + 1);
        if (i % 2 == 1) {
            if (i + 1 < n) {
                const int r = standing_risk(board, us) + king_risk(board, us);
                line.ply_risk[i - 1] = r;
                total += r;
            }
            if (board.inCheck()) {
                Movelist ml;
                movegen::legalmoves(ml, board);
                if (ml.empty()) mate_threat = true;  // конец ветки — нас матуют
            }
        }
        for (int j = i; j >= 0; --j) board.unmakeMove(line.seq[j]);
    }
    if (!mate_threat) {
        line_replay(board, line, n);
        total += standing_risk(board, us) + king_risk(board, us);
        for (int j = n - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
    }
    if (mate_threat) total += MATE_THREAT;
    return total;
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
        line.score -= risk;

        // Зелёный момент: ветка чиста от риска — Risk подтверждает её
        // ключевой ход (стратег-метка может уже стоять, дубль снимется).
        if (risk < RISK_GREEN && !mate_threat) {
            int at = -1;
            for (int i = 0; i < static_cast<int>(line.tags.size()); ++i)
                if (line.tags[i] == SEG_ATTACK) { at = i; break; }
            const int key = (at >= 0) ? 2 * at : 0;
            green_push(line, line.seq[key], (at >= 0) ? SEG_ATTACK : SEG_DEV);
        }

        // Точечные пометки: каждый рискованный наш ход — своя, с виновником.
        int worst_ply = -1, worst_val = -1;
        for (int i = 0; i < static_cast<int>(line.ply_risk.size()); i += 2) {
            const int r = line.ply_risk[i];
            if (r < RISK_NOTE_MIN) continue;
            if (r > worst_val) {
                worst_val = r;
                worst_ply = i;
            }
            Note n;
            n.domain = (i / 2 < static_cast<int>(line.tags.size()))
                           ? line.tags[i / 2] : SEG_ATTACK;
            n.bad  = line.seq[i];
            n.text = "рискованное место: ход оставляет материал под разменом";
            line.notes.push_back(n);
        }
        if (mate_threat) {
            const int last = (static_cast<int>(line.seq.size()) - 1) & ~1;
            Note n;
            n.domain = (last / 2 < static_cast<int>(line.tags.size()))
                           ? line.tags[last / 2] : SEG_ATTACK;
            n.bad  = line.seq[last];
            n.text = "ветка ведет под мат";
            line.notes.push_back(n);
        }

        // Саб Risk: ветка целиком слишком рискованна — стратегу на доработку.
        if (risk < RISK_HARD) continue;
        if (worst_ply < 0) worst_ply = 0;

        const int domain = (worst_ply / 2 < static_cast<int>(line.tags.size()))
                               ? line.tags[worst_ply / 2] : SEG_ATTACK;
        const bool fixed = (domain == SEG_ATTACK)
                               ? pvp_rework_attack(board, line, line.notes, "Risk")
                               : pve_rework_dev(board, line, line.notes, "Risk");
        if (fixed) {
            bool mate2 = false;
            const int risk2 = scan_risk(board, line, us, mate2);
            line.score = line_final_eval(board, line, us) - risk2;  // свежая цена
            if (mate2 || risk2 >= RISK_HARD) {
                line.disputed = true;  // доработка не спасла — согласия нет
            }
        } else {
            line.disputed = true;  // стратег ветку не отдал — суд у Eval
        }
    }
}

}  // namespace se
