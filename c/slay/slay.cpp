// Slay — базовая личность (охота без eval-страха и без системы рисков)
// и раздвоение: ролл один на партию, 30% на честный Extra Impossible.
#include <algorithm>
#include <chrono>
#include <iostream>

#include "core.hpp"

namespace slay {

// ---- Slay: базовая личность (без eval-страха и без системы рисков) ----
constexpr int SLAY_DEPTH      = 4;    // чётная: линия всегда кончается ходом противника
constexpr int SLAY_MATERIAL_W = 100;  // материал / 100: знает цены, вес грошовый
constexpr int KING_PRESSURE   = 40;   // за каждую атаку на чужого короля
constexpr int SLAY_CHECK_BONUS = 60;  // шах — это контент
constexpr int SLAY_REP_PENALTY = 150; // скучаю-детектор (повтор = повтор контента)
constexpr int SLAY_NODE_CAP   = 200000; // потолок узлов за один go
// ---- Раздвоение личности ----
// Базовая Slay — охота без страха; вторая личность — честный Extra Impossible.
// Ролл один на партию: при первом go после ucinewgame, AUTO = 30% на EI.
Persona g_persona  = Persona::AUTO;
Persona g_active   = Persona::SLAY;
bool    g_decided  = false;
long long g_slay_nodes = 0;

void decide_persona(std::mt19937& rng) {
    if (g_decided) return;
    if (g_persona == Persona::EI)        g_active = Persona::EI;
    else if (g_persona == Persona::SLAY) g_active = Persona::SLAY;
    else {
        std::uniform_int_distribution<int> roll(0, 99);
        g_active = (roll(rng) < 30) ? Persona::EI : Persona::SLAY;
        std::cout << "info string personality "
                  << (g_active == Persona::EI ? "ei" : "slay") << "\n";
    }
    g_decided = true;
}

// ---- Базовая Slay: охота ----

// Материал стороны, чистые цены, без PST (PST уволен вместе со страхом).
int mat_sum(const Board& board, Color color) {
    int s = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE) continue;
        if (p.color() == color && p.type() != PieceType::KING)
            s += piece_value(p.type());
    }
    return s;
}

// Жирность позиции для side: цены чужих фигур под ударом + давление на короля.
// Цены здесь — меню, а не счёт: атаковать дорогое = iconic.
int hunt_score(const Board& board, Color side) {
    Color them = opposite(side);
    int s = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != them) continue;
        Bitboard att = get_attackers(board, side, sq);
        if (!att) continue;
        if (p.type() == PieceType::KING) {
            s += att.count() * KING_PRESSURE;
        } else {
            s += piece_value(p.type()) / 2;
        }
    }
    return s;
}

// Оценка листа с точки зрения our. Материал — грошовый тай-брейк.
int slay_eval(Board& board, Color our) {
    Color them = opposite(our);
    int s = hunt_score(board, our) - hunt_score(board, them);
    if (board.sideToMove() == them && board.inCheck()) s += SLAY_CHECK_BONUS;
    s += (mat_sum(board, our) - mat_sum(board, them)) / SLAY_MATERIAL_W;
    return s;
}

// Минимакс на 4 ply: наши ходы максимизируют вайб, противник — минимизирует.
int slay_search(Board& board, Color our, int depth, int alpha, int beta) {
    if (depth == 0 || ++g_slay_nodes > SLAY_NODE_CAP) return slay_eval(board, our);
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty())
        return board.inCheck()
                   ? (board.sideToMove() == our ? -MATE_SCORE : MATE_SCORE)
                   : 0;
    std::vector<Move> ordered = ordered_top(board, ml, static_cast<int>(ml.size()));
    bool maximize = (board.sideToMove() == our);
    int best = maximize ? -INF : INF;
    for (Move m : ordered) {
        board.makeMove(m);
        int s = slay_search(board, our, depth - 1, alpha, beta);
        board.unmakeMove(m);
        if (maximize) {
            if (s > best) best = s;
            if (best > alpha) alpha = best;
        } else {
            if (s < best) best = s;
            if (best < beta) beta = best;
        }
        if (beta <= alpha) break;
    }
    return best;
}

// Выбор хода базовой Slay: максимум вайба, детерминированный (тай-брейк —
// порядок mvv-lva, то есть самая жирная цель). Никакого пула, никакого риска.
RootResult slay_pick(Board& board, int depth) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return {"", 0};
    Color our = board.sideToMove();
    std::vector<Move> ordered = ordered_top(board, ml, static_cast<int>(ml.size()));

    Move bestm = ordered[0];
    int best = -INF;
    for (Move m : ordered) {
        board.makeMove(m);
        int strength;
        if (is_checkmate_after(board)) {
            strength = MATE_SCORE;
        } else {
            strength = slay_search(board, our, depth - 1, -INF, INF);
        }
        board.unmakeMove(m);

        strength += strategy_bonus(board, m);

        // Скучаю-детектор: ход плох, если противник в ответ может вернуть
        // партию в уже виденную позицию. Не страх — презрение к повторам.
        {
            board.makeMove(m);
            Movelist replies;
            movegen::legalmoves(replies, board);
            int worst_seen = 0;
            for (int i = 0; i < replies.size(); ++i) {
                board.makeMove(replies[i]);
                auto seen_it = g_seen.find(board.hash());
                if (seen_it != g_seen.end())
                    worst_seen = std::max(worst_seen, seen_it->second);
                board.unmakeMove(replies[i]);
            }
            board.unmakeMove(m);
            if (worst_seen >= REP_HARD) strength -= 500;
            else strength -= worst_seen * SLAY_REP_PENALTY;
        }

        if (strength > best) { best = strength; bestm = m; }
    }
    return {uci::moveToUci(bestm), best};
}

RootResult slay_go(Board& board, long long movetime_ms) {
    clear_caches();
    g_slay_nodes = 0;
    auto t0 = std::chrono::steady_clock::now();
    RootResult result{"", 0};
    for (int d = 2; d <= SLAY_DEPTH; d += 2) {
        RootResult r = slay_pick(board, d);
        if (r.uci.empty()) break;
        result = r;
        long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0)
                                .count();
        int score = r.best_score;
        if (score > MATE_SCORE / 2) {
            std::cout << "info depth " << d << " score mate 1 time " << elapsed << "\n";
        } else {
            std::cout << "info depth " << d << " score cp " << score
                      << " time " << elapsed << "\n";
        }
        if (movetime_ms > 0 && elapsed > movetime_ms / 2) break;
    }
    return result;
}

}  // namespace slay
