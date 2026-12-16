// See (¿¿¿) — Саб-оценщик PvP: вердикты по позиции и проверка веток,
// чтобы Стратег PvP не дурил. Развитие спрашивает у него «насколько
// хороша позиция» — pvp_ask.
#include <algorithm>

#include "core.hpp"

namespace se {

Verdict audit_position(const Board& board, Color us) {
    Verdict v;
    Color them = opposite(us);
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != us) continue;
        if (p.type() == PieceType::KING) continue;
        Bitboard att = get_attackers(board, them, sq);
        if (!att) continue;
        Bitboard def = get_attackers(board, us, sq);
        if (def.count() == 0) {
            ++v.disasters;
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
        if (att_min < piece_value(p.type())) ++v.bads;
        else if (att_cnt > static_cast<int>(def.count())) ++v.reinforcements;
    }
    return v;
}

int audit_penalty(const Verdict& v) {
    return AUDIT_DISASTER * v.disasters + AUDIT_BAD * v.bads + AUDIT_REINF * v.reinforcements;
}

// «Насколько хороша позиция»: если ходить нам — лучший наш ответ, если
// противнику — его лучший (то есть наш худший случай). Честная цена
// позиции без прикрас; глубина 2-3 — для справок, а не для поиска.
int pvp_ask(Board& board, Color us, int depth) {
    Color side = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return board.inCheck() ? ((side == us) ? -MATE_SCORE : MATE_SCORE) : 0;

    bool maximize = (side == us);
    int best = maximize ? -INF : INF;
    for (int i = 0; i < ml.size(); ++i) {
        int v = move_strength(board, ml[i], us, depth);
        if (maximize) best = std::max(best, v);
        else          best = std::min(best, v);
    }
    return best;
}

// Саб-оценщик PvP: ветка не дурит, если позиция после хода и после лучшего
// ответа противника не провалилась ниже USABLE_MIN и без пиздеца.
bool pvp_usable(Board& board, Move m, Color us) {
    board.makeMove(m);
    Verdict v1 = audit_position(board, us);
    bool ok = true;
    if (audit_penalty(v1) >= AUDIT_DISASTER) {
        ok = false;  // фигура сразу без защитников — дурь, не стратегия
    } else {
        Movelist rml;
        movegen::legalmoves(rml, board);
        if (!rml.empty()) {
            Move reply{};
            int worst = INF;
            for (int i = 0; i < rml.size(); ++i) {
                int val = move_strength(board, rml[i], us, 2);
                if (val < worst) { worst = val; reply = rml[i]; }
            }
            board.makeMove(reply);
            int asked = pvp_ask(board, us, 2);
            board.unmakeMove(reply);
            if (asked < USABLE_MIN) ok = false;  // после лучшего ответа — дно
        }
    }
    board.unmakeMove(m);
    return ok;
}

}  // namespace se
