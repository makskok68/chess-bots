#include <algorithm>
#include <array>
#include <exception>
#include <iostream>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "chess.hpp"  // https://github.com/Disservin/chess-library

using namespace chess;

namespace {

constexpr int LIMIT      = 512;
constexpr int BRANCH     = 3;
constexpr int DEPTH      = 3;
constexpr int INF        = 1'000'000'000;
constexpr int MATE_SCORE = 90'000;

Color opposite(Color c) { return c == Color::WHITE ? Color::BLACK : Color::WHITE; }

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

// d4 d5 e4 e5 c4 c5 f4 f5 (rank*8 + file)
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

// Аналог board.attackers(color, sq) из python-chess
Bitboard get_attackers(const Board& board, Color color, Square sq) {
    Bitboard occ  = board.occ();
    Color opp     = opposite(color);
    Bitboard att  = 0;
    att |= attacks::pawn(opp, sq)   & board.pieces(PieceType::PAWN, color);
    att |= attacks::knight(sq)      & board.pieces(PieceType::KNIGHT, color);
    att |= attacks::king(sq)        & board.pieces(PieceType::KING, color);
    att |= attacks::bishop(sq, occ) &
           (board.pieces(PieceType::BISHOP, color) | board.pieces(PieceType::QUEEN, color));
    att |= attacks::rook(sq, occ) &
           (board.pieces(PieceType::ROOK, color)   | board.pieces(PieceType::QUEEN, color));
    return att;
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

int quick_score(Board& board, Move move) {
    int s = 0;
    if (board.isCapture(move)) {
        Piece target = board.at(move.to());
        if (target.type() != PieceType::NONE)
            s += piece_value(target.type());
    }
    board.makeMove(move);
    bool check = board.inCheck();
    board.unmakeMove(move);
    if (check) s += 50;
    if (is_center(move.to())) s += 20;
    return s;
}

std::vector<Move> ordered_top(Board& board, const std::vector<Move>& moves, int n) {
    std::vector<std::pair<int, Move>> scored;
    scored.reserve(moves.size());
    for (Move m : moves) scored.emplace_back(quick_score(board, m), m);
    std::sort(scored.begin(), scored.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });

    int take = std::min<int>(n, static_cast<int>(scored.size()));
    std::vector<Move> out;
    out.reserve(take);
    for (int i = 0; i < take; ++i) out.push_back(scored[i].second);
    return out;
}

bool is_insufficient_material(const Board& board) {
    int minors = 0;
    for (int i = 0; i < 64; ++i) {
        PieceType pt = board.at(Square(i)).type();
        if (pt == PieceType::NONE || pt == PieceType::KING) continue;
        if (pt == PieceType::BISHOP || pt == PieceType::KNIGHT) minors++;
        else return false;
    }
    return minors <= 1;
}

int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.size() == 0) {
        if (board.inCheck())
            return (board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE;
        return 0;
    }
    if (depth == 0) {
        if (is_insufficient_material(board)) return 0;
        return eval_material(board) * (perspective == Color::WHITE ? 1 : -1);
    }

    std::vector<Move> moves;
    moves.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) moves.push_back(ml[i]);

    auto top = ordered_top(board, moves, BRANCH);

    if (board.sideToMove() == perspective) {
        int best = -INF;
        for (Move m : top) {
            board.makeMove(m);
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta);
            board.unmakeMove(m);
            if (v > best) best = v;
            if (best > alpha) alpha = best;
            if (alpha >= beta) break;
        }
        return best;
    }
    int worst = INF;
    for (Move m : top) {
        board.makeMove(m);
        int v = alpha_beta(board, perspective, depth - 1, alpha, beta);
        board.unmakeMove(m);
        if (v < worst) worst = v;
        if (worst < beta) beta = worst;
        if (alpha >= beta) break;
    }
    return worst;
}

std::string pick_move(Board& board, std::mt19937& rng) {
    Movelist ml;
    movegen::legalmoves(ml, board);

    std::vector<Move> legal;
    legal.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) legal.push_back(ml[i]);
    if (legal.empty()) return "";

    Color our_color = board.sideToMove();

    struct Entry { Move m; int risk; int strength; };
    std::vector<Entry> scored;
    scored.reserve(legal.size());
    for (Move m : legal) {
        int risk = score_risk(board, m);
        board.makeMove(m);
        int strength = alpha_beta(board, our_color, DEPTH - 1, -INF, INF);
        board.unmakeMove(m);
        scored.push_back({m, risk, strength});
    }

    std::vector<Entry> allowed;
    for (const auto& e : scored)
        if (e.risk <= LIMIT) allowed.push_back(e);

    if (allowed.empty()) {
        std::sort(scored.begin(), scored.end(),
                  [](const Entry& a, const Entry& b) { return a.risk < b.risk; });
        int take = std::min<int>(5, static_cast<int>(scored.size()));
        for (int i = 0; i < take; ++i) allowed.push_back(scored[i]);
    }

    int best = -INF;
    for (const auto& e : allowed) best = std::max(best, e.strength);
    std::vector<Entry> top;
    for (const auto& e : allowed)
        if (e.strength >= best - 20) top.push_back(e);

    std::uniform_int_distribution<size_t> dist(0, top.size() - 1);
    return uci::moveToUci(top[dist(rng)].m);
}

} // namespace

int main(int argc, char** argv) {
    std::string fen;
    if (argc > 1) {
        for (int i = 1; i < argc; ++i) {
            if (i > 1) fen += ' ';
            fen += argv[i];
        }
    } else {
        std::getline(std::cin, fen);
    }

    // trim
    {
        auto s = fen.find_first_not_of(" \t\r\n");
        auto e = fen.find_last_not_of(" \t\r\n");
        fen = (s == std::string::npos) ? "" : fen.substr(s, e - s + 1);
    }

    Board board;  // по умолчанию — стартовая позиция
    if (!fen.empty()) {
        try {
            board.setFen(fen);
        } catch (const std::exception& e) {
            std::cerr << "Bad FEN: " << e.what() << "\n";
            return 1;
        }
    }

    // Защита от позиций без королей (movegen::legalmoves на них ассертит)
    if (!board.pieces(PieceType::KING, Color::WHITE) ||
        !board.pieces(PieceType::KING, Color::BLACK)) {
        std::cerr << "Bad FEN: missing king(s)\n";
        return 1;
    }

    std::mt19937 rng(std::random_device{}());
    std::string best = pick_move(board, rng);
    if (best.empty()) {
        std::cerr << "No legal moves\n";
        return 1;
    }
    std::cout << best << std::endl;
    return 0;
}
