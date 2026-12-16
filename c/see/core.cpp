// See (¿¿¿) — ядро: Eval-модуль, риски, поиск, развитие-примитивы.
// Всё, что не личность. Личности — development.cpp, pve.cpp, pvp.cpp,
// audit.cpp, risk.cpp; роутер — main.cpp.
#include <algorithm>
#include <array>
#include <chrono>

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

int strategy_bonus(Board& board, Move m, int check_w) {
    int s = 0;
    if (board.givesCheck(m) != CheckType::NO_CHECK) s += 50 * check_w;
    if (m.promotionType() != PieceType::NONE) s += piece_value(m.promotionType()) / 4;
    Piece victim = board.at(m.to());
    if (victim.type() != PieceType::NONE) s += piece_value(victim.type()) / 10;
    return s;
}

int mvv_lva(Board& board, Move m) {
    int s = 0;
    if (board.givesCheck(m) != CheckType::NO_CHECK) s += 100000;
    Piece victim = board.at(m.to());
    if (victim.type() == PieceType::NONE) {
        if (m.promotionType() != PieceType::NONE) s += piece_value(m.promotionType());
        return s;
    }
    Piece attacker = board.at(m.from());
    int v = piece_value(victim.type());
    // LVA не для короля: piece_value(KING)=20000 превращало взятие королём
    // в худший ход позиции, BRANCH его отрезал — взятия королём невидимы в поиске.
    int a = (attacker.type() != PieceType::NONE &&
             attacker.type() != PieceType::underlying::KING)
                ? piece_value(attacker.type())
                : 0;
    return s + v * 10 - a;
}

std::vector<Move> ordered_top(Board& board, const Movelist& ml, int n) {
    std::vector<std::pair<int, Move>> scored;
    scored.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) scored.emplace_back(mvv_lva(board, ml[i]), ml[i]);
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    int take = std::min<int>(n, static_cast<int>(scored.size()));
    std::vector<Move> out;
    out.reserve(take);
    for (int i = 0; i < take; ++i) out.push_back(scored[i].second);
    return out;
}

// ---- кэши поиска (чистятся на каждом go / ucinewgame) ----

std::unordered_map<std::uint64_t, int> g_leaf;  // стат-оценка листьев: hash -> value

struct TTKey {
    std::uint64_t hash;
    int depth;
    int alpha;
    int beta;
    bool operator==(const TTKey& o) const noexcept {
        return hash == o.hash && depth == o.depth && alpha == o.alpha && beta == o.beta;
    }
};

struct TTKeyHash {
    std::size_t operator()(const TTKey& k) const noexcept {
        std::uint64_t h = k.hash;
        h ^= std::uint64_t(k.depth + 1) * 0x9E3779B97F4A7C15ull;
        h ^= std::uint64_t(k.alpha + INF + 1) * 0xC2B2AE3D27D4EB4Full;
        h ^= std::uint64_t(k.beta + INF + 1) * 0x165667B19E3779F9ull;
        return static_cast<std::size_t>(h);
    }
};

std::unordered_map<TTKey, int, TTKeyHash> g_tt;

void clear_caches() {
    g_leaf.clear();
    g_tt.clear();
}

int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta) {
    bool chk = board.inCheck();
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty())
        return chk ? ((board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE) : 0;

    if (depth == 0) {
        std::uint64_t h = board.hash();
        auto it = g_leaf.find(h);
        if (it != g_leaf.end()) return it->second;
        int v = eval_module(board, perspective);
        g_leaf[h] = v;
        return v;
    }

    if (board.isInsufficientMaterial()) return 0;

    TTKey key{board.hash(), depth, alpha, beta};
    auto cached = g_tt.find(key);
    if (cached != g_tt.end()) return cached->second;

    std::vector<Move> moves = chk ? std::vector<Move>()
                                  : ordered_top(board, ml, BRANCH);
    if (chk) {
        moves.reserve(ml.size());
        for (int i = 0; i < ml.size(); ++i) moves.push_back(ml[i]);
    }

    int value;
    if (board.sideToMove() == perspective) {
        int best = -INF;
        for (Move m : moves) {
            board.makeMove(m);
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta);
            board.unmakeMove(m);
            if (v > best) best = v;
            if (best > alpha) alpha = best;
            if (alpha >= beta) break;
        }
        value = best;
    } else {
        int worst = INF;
        for (Move m : moves) {
            board.makeMove(m);
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta);
            board.unmakeMove(m);
            if (v < worst) worst = v;
            if (worst < beta) beta = worst;
            if (alpha >= beta) break;
        }
        value = worst;
    }

    g_tt[key] = value;
    return value;
}

bool is_checkmate_after(Board& board) {
    if (!board.inCheck()) return false;
    Movelist ml;
    movegen::legalmoves(ml, board);
    return ml.empty();
}

int move_strength(Board& board, Move m, Color perspective, int depth) {
    board.makeMove(m);
    int s;
    if (is_checkmate_after(board)) {
        // Знак по perspective: после makeMove(m) заматована сторона хода.
        s = (board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE;
    } else {
        s = alpha_beta(board, perspective, depth - 1, -INF, INF);
    }
    board.unmakeMove(m);
    return s;
}

RootResult pick_one(Board& board, std::mt19937& rng, int depth) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return {"", 0};

    Color our = board.sideToMove();

    std::vector<int> raws;
    raws.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) raws.push_back(score_risk(board, ml[i]));
    std::vector<std::pair<Move, int>> allowed;  // move, raw risk
    for (int i = 0; i < ml.size(); ++i) {
        if (raws[i] <= RISK_CAP)
            allowed.emplace_back(ml[i], raws[i]);
    }
    if (allowed.empty()) {
        std::vector<int> idx(ml.size());
        for (int i = 0; i < (int)idx.size(); ++i) idx[i] = i;
        std::stable_sort(idx.begin(), idx.end(),
                         [&](int a, int b) { return raws[a] < raws[b]; });
        int take = std::min<int>(5, static_cast<int>(idx.size()));
        for (int i = 0; i < take; ++i) allowed.emplace_back(ml[idx[i]], raws[idx[i]]);
    }

    struct Entry { Move m; int risk; int strength; };
    std::vector<Entry> scored;
    int best = -INF;

    for (const auto& [m, risk] : allowed) {
        board.makeMove(m);
        int strength;
        if (is_checkmate_after(board)) {
            strength = MATE_SCORE;
        } else {
            int a = (best > -INF) ? best - ALPHA_MARGIN : -INF;
            strength = alpha_beta(board, our, depth - 1, a, INF);
            if (strength <= a) {
                // fail-low: истинное значение <= best-21, в пул не попадает
                board.unmakeMove(m);
                continue;
            }
        }
        board.unmakeMove(m);
        strength += strategy_bonus(board, m, 1);
        strength -= risk / RISK_PENALTY;
        scored.push_back({m, risk, strength});
        if (strength > best) best = strength;
    }

    if (scored.empty()) return {"", 0};

    std::vector<Entry> top;
    for (const auto& e : scored)
        if (e.strength >= best - POOL_WINDOW) top.push_back(e);
    std::stable_sort(top.begin(), top.end(),
                     [](const Entry& a, const Entry& b) { return a.risk < b.risk; });
    int pool = std::max(1, static_cast<int>(top.size()) / 2);

    std::uniform_int_distribution<int> dist(0, pool - 1);
    return {uci::moveToUci(top[dist(rng)].m), best};
}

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

bool is_forbidden(const std::vector<Note>& anti, int domain, Move m) {
    for (const Note& n : anti)
        if (n.domain == domain && n.bad == m) return true;
    return false;
}

// Применяет первые plies ходов линии (не больше длины); отмотку делает
// вызывающий, либо line_final_eval, если нужен только eval конца.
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
