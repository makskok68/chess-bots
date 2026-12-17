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

    // Развитие: кони/слоны на исходных клетках — приёмке видно, кто не проснулся.
    static const int HOME_MINORS[2][4] = {{1, 6, 2, 5}, {57, 62, 58, 61}};  // b1 g1 c1 f1 / b8 g8 c8 f8
    const int* home = HOME_MINORS[us == Color::WHITE ? 0 : 1];
    for (int k = 0; k < 4; ++k) {
        const Piece p = board.at(Square(home[k]));
        if (p.type() == PieceType::KNIGHT || p.type() == PieceType::BISHOP) ++v.dev_gaps;
    }

    // Пешечная структура: сдвоенные и изолированные — по файлам.
    {
        int pf[8] = {0};
        for (int i = 0; i < 64; ++i) {
            const Square sq(i);
            const Piece p = board.at(sq);
            if (p.type() == PieceType::PAWN && p.color() == us) ++pf[static_cast<int>(sq.file())];
        }
        for (int f = 0; f < 8; ++f) {
            if (pf[f] > 1) v.pawn_gaps += pf[f] - 1;
            if (pf[f] > 0 && (f == 0 || pf[f - 1] == 0) && (f == 7 || pf[f + 1] == 0)) ++v.pawn_gaps;
        }
    }

    // Король дома, пока рокировка ещё жива: право есть, а он всё на e-файле —
    // часть стратегии просрочена. Права сгорели — шума не делаем.
    {
        const Square ksq = board.kingSq(us);
        if (board.castlingRights().has(us) &&
            static_cast<int>(ksq.file()) == 4 &&
            static_cast<int>(ksq.rank()) == (us == Color::WHITE ? 0 : 7)) ++v.king_home;
    }

    return v;
}

int audit_penalty(const Verdict& v) {
    return AUDIT_DISASTER * v.disasters + AUDIT_BAD * v.bads + AUDIT_REINF * v.reinforcements;
}

int audit_penalty_full(const Verdict& v) {
    return audit_penalty(v) + AUDIT_DEV * v.dev_gaps + AUDIT_PAWN * v.pawn_gaps + AUDIT_KING * v.king_home;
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

}  // namespace se
