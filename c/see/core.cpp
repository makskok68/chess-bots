// See (¿¿¿) — ядро: Eval-модуль, рисковая оценка, развитие-примитивы,
// сервисы конвейера (best_reply/best_attack/линии). Поиск — search.cpp,
// кеш планов — plan_cache.cpp, личности-станции — pve/pvp/strategy/risk/eval,
// роутер — router.cpp, протокол — main.cpp.
#include <algorithm>
#include <array>

#include "core.hpp"

namespace se {

int piece_importance(PieceType pt) {
    switch (pt.internal()) {
        case PieceType::underlying::PAWN:   return 1;
        case PieceType::underlying::KNIGHT: return 3;
        case PieceType::underlying::BISHOP: return 3;
        case PieceType::underlying::ROOK:   return 5;
        case PieceType::underlying::QUEEN:  return 9;
        case PieceType::underlying::KING:   return 100;
        default: return 0;
    }
}

int piece_value(PieceType pt) {
    switch (pt.internal()) {
        case PieceType::underlying::PAWN:   return 100;
        case PieceType::underlying::KNIGHT: return 320;
        case PieceType::underlying::BISHOP: return 330;
        case PieceType::underlying::ROOK:   return 500;
        case PieceType::underlying::QUEEN:  return 900;
        case PieceType::underlying::KING:   return 20000;
        default: return 0;
    }
}

int pst_bonus_type(PieceType pt) {
    switch (pt.internal()) {
        case PieceType::underlying::PAWN:   return 10;
        case PieceType::underlying::KNIGHT: return 25;
        case PieceType::underlying::BISHOP: return 20;
        case PieceType::underlying::ROOK:   return 10;
        case PieceType::underlying::QUEEN:  return 15;
        default: return 0;
    }
}

const std::array<bool, 64> CENTER_MASK = [] {
    std::array<bool, 64> m{};
    for (int s : {26, 27, 28, 29, 34, 35, 36, 37}) m[s] = true;
    return m;
}();

bool is_center(Square sq) { return CENTER_MASK[sq.index()]; }

int pst_bonus(PieceType pt, Square sq) {
    if (pt == PieceType::KING) return 0;
    int bonus = 0;
    if (is_center(sq)) bonus += pst_bonus_type(pt);
    if (pt == PieceType::PAWN) {
        int file = static_cast<int>(sq.file());
        int rank = static_cast<int>(sq.rank());
        if (file == 0 || file == 7) bonus -= 10;
        bonus += (rank <= 3 ? rank : 7 - rank) * 5;
    }
    return bonus;
}

int eval_material(const Board& board) {
    int score = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE) continue;
        int val = piece_value(p.type()) + pst_bonus(p.type(), sq);
        score += (p.color() == Color::WHITE) ? val : -val;
    }
    return score;
}

// Eval-модуль: единственная точка правды о позиции. Risk спорит со
// Стратегом именно через него — разница «после/до» и есть выгода ветки.
int eval_module(Board& board, Color perspective) {
    return eval_material(board) * (perspective == Color::WHITE ? 1 : -1);
}

// Аналог board.attackers(color, sq) из python-chess
Bitboard get_attackers(const Board& board, Color color, Square sq) {
    Bitboard occ = board.occ();
    Color opp    = opposite(color);
    Bitboard att = 0;
    att |= attacks::pawn(opp, sq)   & board.pieces(PieceType::PAWN, color);
    att |= attacks::knight(sq)      & board.pieces(PieceType::KNIGHT, color);
    att |= attacks::king(sq)        & board.pieces(PieceType::KING, color);
    att |= attacks::bishop(sq, occ) &
           (board.pieces(PieceType::BISHOP, color) | board.pieces(PieceType::QUEEN, color));
    att |= attacks::rook(sq, occ) &
           (board.pieces(PieceType::ROOK, color)   | board.pieces(PieceType::QUEEN, color));
    return att;
}

// King risk: король — не «висящая фигура», его нельзя просто съесть,
// и standing_risk его не видит. Его опасность другая: чужие атаки по зоне
// короля, дырявый пешечный щит, открытые линии к нему. Это не eval — это
// система рисков: платят за неё ходы и ветки, материал не трогается.
int king_risk(const Board& board, Color us) {
    const Color them = opposite(us);
    const Square ksq = board.kingSq(us);
    const int kf  = static_cast<int>(ksq.file());
    const int kr  = static_cast<int>(ksq.rank());
    const int fwd = (us == Color::WHITE) ? 1 : -1;
    const int home = (us == Color::WHITE) ? 0 : 7;
    int risk = 0;

    // Пешечный щит: три поля перед королём, пока он на своей задней
    // паре горизонталей (засел); дырка в щите — +60 (цена пешечного
    // размена на фланге короля). Без пешек щита нет — не считаем.
    if (board.pieces(PieceType::PAWN, us) &&
        (kr == home || kr == home + fwd)) {
        for (int df = -1; df <= 1; ++df) {
            const int f = kf + df, r = kr + fwd;
            if (f < 0 || f > 7) continue;
            const Piece p = board.at(Square(r * 8 + f));
            if (p.type() != PieceType::PAWN || p.color() != us) risk += 60;
        }
    }

    // Чужие в зоне короля: атаки на поле короля и соседей, взвешенные по
    // силе гостя; наши хиты по тем же полям вычитаются (по 40 за хит).
    int att_w = 0, def_hits = 0;
    for (int df = -1; df <= 1; ++df)
        for (int dr = -1; dr <= 1; ++dr) {
            const int f = kf + df, r = kr + dr;
            if (f < 0 || f > 7 || r < 0 || r > 7) continue;
            const Square sq(r * 8 + f);
            Bitboard att = get_attackers(board, them, sq);
            while (att) {
                const PieceType t = board.at(Square(att.pop())).type();
                if (t == PieceType::PAWN)          att_w += 30;
                else if (t == PieceType::KNIGHT)   att_w += 70;
                else if (t == PieceType::BISHOP)   att_w += 70;
                else if (t == PieceType::ROOK)     att_w += 100;
                else if (t == PieceType::QUEEN)    att_w += 140;
                // король гостя зоной не считается
            }
            def_hits += static_cast<int>(get_attackers(board, us, sq).count());
        }
    if (att_w > def_hits * 40) risk += att_w - def_hits * 40;

    // Открытые/полуоткрытые линии к королю: тяжёлая фигура гостя на файле
    // без наших пешек (полуоткрытый — дешевле: наша пешка там всё же была).
    for (int df = -1; df <= 1; ++df) {
        const int f = kf + df;
        if (f < 0 || f > 7) continue;
        bool our_pawn = false, their_pawn = false, their_heavy = false;
        for (int r = 0; r < 8; ++r) {
            const Piece p = board.at(Square(r * 8 + f));
            if (p.type() == PieceType::PAWN) {
                if (p.color() == us) our_pawn = true; else their_pawn = true;
            } else if (p.color() == them &&
                       (p.type() == PieceType::ROOK || p.type() == PieceType::QUEEN))
                their_heavy = true;
        }
        if (!our_pawn && their_heavy) risk += their_pawn ? 50 : 90;
    }
    return risk;
}

// Сколько взятий/шахов есть у стороны, которой сейчас ходить (хаос позиции)
int unpredictability_raw(Board& board) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    int count = 0;
    for (int i = 0; i < ml.size(); ++i) {
        if (board.isCapture(ml[i]) || board.givesCheck(ml[i]) != CheckType::NO_CHECK) ++count;
    }
    return count;
}

int score_risk(Board& board, Move move) {
    Piece piece = board.at(move.from());
    if (piece.type() == PieceType::NONE) return LIMIT;
    int imp = piece_importance(piece.type());
    int score = 0;
    Color us   = board.sideToMove();
    Color them = opposite(us);

    Piece captured = board.at(move.to());

    board.makeMove(move);
    {
        Bitboard attackers = get_attackers(board, them, move.to());
        if (attackers) {
            Bitboard defenders = get_attackers(board, us, move.to());
            if (!defenders) {
                score += imp * 4;
            } else {
                int cheapest = 1000;
                Bitboard bb = attackers;
                while (bb) {
                    Square s(bb.pop());
                    Piece ap = board.at(s);
                    if (ap.type() != PieceType::NONE)
                        cheapest = std::min(cheapest, piece_importance(ap.type()));
                }
                score += (imp > cheapest) ? (imp - cheapest) * 2 : 1;
            }
        }
        for (int i = 0; i < 64; ++i) {
            Square sq(i);
            Piece p = board.at(sq);
            if (p.type() == PieceType::NONE) continue;
            if (p.color() == us)             continue;
            if (p.type() == PieceType::KING) continue;
            if (get_attackers(board, us, sq))
                score -= std::max(1, piece_importance(p.type()) / 2);
        }
        score += (unpredictability_raw(board) * UNPRED_WEIGHT) / 2;
    }
    board.unmakeMove(move);

    if (captured.type() != PieceType::NONE)
        score -= piece_importance(captured.type());

    if (piece.type() == PieceType::QUEEN && board.fullMoveNumber() < 8) score += 3;

    std::string u = uci::moveToUci(move);
    if (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8") score -= 3;

    if (is_center(move.to())) score -= 1;

    if ((piece.type() == PieceType::KNIGHT || piece.type() == PieceType::BISHOP)
        && board.fullMoveNumber() <= 5) {
        int home = (us == Color::WHITE) ? 0 : 7;
        if (static_cast<int>(move.from().rank()) == home) score -= 2;
    }

    return std::max(0, score);
}

// ---- кэши поиска (чистятся на каждом go / ucinewgame) ----

// Сколько "единиц развития" не выполнено: кони/слоны/ферзь на исходных
// клетках и некоронованный король.
int undeveloped_units(const Board& board, Color us) {
    const int home = (us == Color::WHITE) ? 0 : 7;
    int cnt = 0;
    for (int f = 0; f < 8; ++f) {
        Square sq(home * 8 + f);
        Piece p = board.at(sq);
        if (p.color() != us) continue;
        if (p.type() == PieceType::KNIGHT || p.type() == PieceType::BISHOP ||
            p.type() == PieceType::QUEEN)
            ++cnt;
    }
    Square ksq = board.kingSq(us);
    if (static_cast<int>(ksq.rank()) == home && static_cast<int>(ksq.file()) == 4) ++cnt;
    return cnt;
}

// Режим развития: пока есть что развивать и партия молодая.
bool in_development(const Board& board, Color us) {
    if (board.fullMoveNumber() > OPENING_MAX_MOVE) return false;
    return undeveloped_units(board, us) >= 1;
}

// Развивающий ход: рокировка, вывод коня/слона с начальной горизонтали,
// центральная пешка на четвёртую горизонталь.
bool is_developing(Board& board, Move m, Color us) {
    Piece p = board.at(m.from());
    if (p.type() == PieceType::NONE || p.color() != us) return false;
    std::string u = uci::moveToUci(m);
    if (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8") return true;
    const int home = (us == Color::WHITE) ? 0 : 7;
    if (static_cast<int>(m.from().rank()) != home) return false;
    switch (p.type().internal()) {
        case PieceType::underlying::KNIGHT:
        case PieceType::underlying::BISHOP:
            return true;
        case PieceType::underlying::PAWN: {
            int file = static_cast<int>(m.from().file());
            if (file < 2 || file > 5) return false;
            int rank_to = static_cast<int>(m.to().rank());
            int dir     = (us == Color::WHITE) ? 1 : -1;
            return rank_to == static_cast<int>(m.from().rank()) + dir;
        }
        default:
            return false;
    }
}

// ---- сервисы ядра для конвейера ----

// Лучший ход стороны, чья очередь: она максимизирует свою игру с точки
// зрения perspective — противник тем самым минимизирует оценку perspective.
Move best_reply(Board& board, Color perspective) {
    Color side = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return Move{};
    const bool maximize = (side == perspective);
    Move best{};
    int bestv = maximize ? -INF : INF;
    for (int i = 0; i < ml.size(); ++i) {
        int v = move_strength(board, ml[i], perspective, PVE_REPLY_D);
        if (maximize ? (v > bestv) : (v < bestv)) { bestv = v; best = ml[i]; }
    }
    return best;
}

// Лучшее взятие или шах стороны us (ожидается, что она на очереди).
Move best_attack(Board& board, Color us) {
    if (board.sideToMove() != us) return Move{};
    Movelist ml;
    movegen::legalmoves(ml, board);
    Move best{};
    int bestv = -INF;
    for (int i = 0; i < ml.size(); ++i) {
        Move m = ml[i];
        if (!board.isCapture(m) && board.givesCheck(m) == CheckType::NO_CHECK) continue;
        int v = move_strength(board, m, us, PVE_REPLY_D) + strategy_bonus(board, m, PVP_CHECK_W);
        if (v > bestv) { bestv = v; best = m; }
    }
    return best;
}

// Сумма цен чужих фигур под нашим боем (король не считается: его место
// знать и так все умеют).
static int attacked_value(const Board& board, Color us) {
    const Color them = opposite(us);
    int total = 0;
    for (int r = 0; r < 8; ++r)
        for (int f = 0; f < 8; ++f) {
            const Square sq = Square(r * 8 + f);
            const Piece p = board.at(sq);
            if (p == Piece::NONE || p.color() != them ||
                p.type() == PieceType::KING)
                continue;
            if (!get_attackers(board, us, sq).empty())
                total += piece_value(p.type());
        }
    return total;
}

// Тихая угроза: ход-не-взятие и не-шах, после которого наше давление на
// чужой двор растёт сильнее всего. Это ходы вида Qf2-g3: доска молчит,
// сеть уже вяжется. Без прироста давления тихой угрозы нет.
Move best_quiet_threat(Board& board, Color us) {
    if (board.sideToMove() != us) return Move{};
    Movelist ml;
    movegen::legalmoves(ml, board);
    const int base = attacked_value(board, us);
    Move best{};
    int bestv = 0;
    for (int i = 0; i < ml.size(); ++i) {
        const Move m = ml[i];
        if (board.isCapture(m) || board.givesCheck(m) != CheckType::NO_CHECK)
            continue;
        board.makeMove(m);
        const int v = attacked_value(board, us) - base;
        board.unmakeMove(m);
        if (v > bestv) { bestv = v; best = m; }
    }
    return best;
}

bool is_forbidden(const std::vector<Note>& anti, int domain, Move m) {
    for (const Note& n : anti)
        if (n.domain == domain && n.bad == m) return true;
    return false;
}

// Применяет первые plies ходов линии (не больше длины); отмотку делает
// вызывающий, либо line_final_eval, если нужен только eval конца.
void green_push(Line& line, Move m, int domain) {
    if (static_cast<int>(line.green.size()) >= GREEN_MAX) return;
    for (const GreenSpot& g : line.green)
        if (g.move == m) return;
    line.green.push_back({m, domain});
}

void line_replay(Board& board, const Line& line, int plies) {
    const int n = std::min<int>(plies, static_cast<int>(line.seq.size()));
    for (int i = 0; i < n; ++i) board.makeMove(line.seq[i]);
}

// Eval конца линии: реплеит ВСЮ линию — доска обязана быть в её начале.
int line_final_eval(Board& board, const Line& line, Color us) {
    const int n = static_cast<int>(line.seq.size());
    line_replay(board, line, n);
    int v = eval_module(board, us);
    if (board.inCheck()) {
        Movelist ml;
        movegen::legalmoves(ml, board);
        if (ml.empty()) v = MATE_SCORE;
    }
    for (int i = n - 1; i >= 0; --i) board.unmakeMove(line.seq[i]);
    return v;
}

}  // namespace se
