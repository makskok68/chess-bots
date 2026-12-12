#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <climits>
#include "chess.hpp"

constexpr int MATE_SCORE = 30000;
constexpr int MAX_DEPTH = 10;
constexpr int BRANCH_FACTOR = 8;

const int PIECE_VALUES[] = {0, 100, 320, 330, 500, 900, 20000};

const int PAWN_PST[64] = {
    0,  0,  0,  0,  0,  0,  0,  0,
    50, 50, 50, 50, 50, 50, 50, 50,
    10, 10, 20, 30, 30, 20, 10, 10,
    5,  5, 10, 25, 25, 10,  5,  5,
    0,  0,  0, 20, 20,  0,  0,  0,
    5, -5,-10,  0,  0,-10, -5,  5,
    5, 10, 10,-20,-20, 10, 10,  5,
    0,  0,  0,  0,  0,  0,  0,  0
};

const int KNIGHT_PST[64] = {
    -50,-40,-30,-30,-30,-30,-40,-50,
    -40,-20,  0,  0,  0,  0,-20,-40,
    -30,  0, 10, 15, 15, 10,  0,-30,
    -30,  5, 15, 20, 20, 15,  5,-30,
    -30,  0, 15, 20, 20, 15,  0,-30,
    -30,  5, 10, 15, 15, 10,  5,-30,
    -40,-20,  0,  5,  5,  0,-20,-40,
    -50,-40,-30,-30,-30,-30,-40,-50
};

struct MoveMetrics {
    chess::Move move;
    int eval;
    int risk;
    int strategy;
    int rbranch; // Итоговая оценка: eval + strategy - risk
};

int evaluate_material(const chess::Board& board) {
    int score = 0;
    for (int i = 0; i < 64; ++i) {
        chess::Square sq(i);
        chess::Piece p = board.at(sq);
        if (p == chess::Piece::NONE) continue;

        chess::PieceType pt = p.type();
        bool is_white = (p.color() == chess::Color::WHITE);

        int val = PIECE_VALUES[static_cast<int>(pt)];

        if (pt == chess::PieceType::PAWN) {
            int idx = is_white ? i : (i ^ 56);
            val += PAWN_PST[idx];
        } else if (pt == chess::PieceType::KNIGHT) {
            int idx = is_white ? i : (i ^ 56);
            val += KNIGHT_PST[idx];
        }

        if (is_white) score += val;
        else score -= val;
    }
    return board.sideToMove() == chess::Color::WHITE ? score : -score;
}

int calculate_risk(const chess::Board& board, const chess::Move& move) {
    int risk = 0;
    chess::Board temp_board = board;
    temp_board.makeMove(move);

    auto attackers = chess::attacks::attackers(temp_board, temp_board.sideToMove(), move.to());
    
    if (attackers) {
        auto defenders = chess::attacks::attackers(temp_board, !temp_board.sideToMove(), move.to());
        
        auto piece = temp_board.at(move.to());
        if (piece != chess::Piece::NONE) {
            int my_val = PIECE_VALUES[static_cast<int>(piece.type())];
            
            if (!defenders) {
                risk += my_val * 2;
            } else {
                int min_attacker_val = 10000;
                auto att_bb = attackers;
                while (att_bb) {
                    int a_sq = att_bb.pop();
                    auto att_piece = temp_board.at(chess::Square(a_sq));
                    if (att_piece != chess::Piece::NONE) {
                        int v = PIECE_VALUES[static_cast<int>(att_piece.type())];
                        if (v < min_attacker_val) min_attacker_val = v;
                    }
                }
                
                if (my_val > min_attacker_val) {
                    risk += (my_val - min_attacker_val);
                }
            }
        }
    }
    return risk;
}

int calculate_strategy(const chess::Board& board, const chess::Move& move) {
    int strategy = 0;
    
    if (board.isCapture(move)) {
        auto captured = board.at(move.to());
        if (captured != chess::Piece::NONE) {
            strategy += PIECE_VALUES[static_cast<int>(captured.type())] * 10; 
        }
    }

    chess::Board temp = board;
    temp.makeMove(move);
    
    if (temp.inCheck()) {
        strategy += 50;
    }
    
    auto game_result = temp.isGameOver();
    if (game_result.first == chess::GameResultReason::CHECKMATE) {
        strategy += MATE_SCORE;
    }

    return strategy;
}

MoveMetrics get_best_move_internal(chess::Board& board, int depth, int alpha, int beta) {
    if (depth == 0) {
        int eval = evaluate_material(board);
        return {chess::Move::NO_MOVE, eval, 0, 0, eval};
    }

    chess::Movelist moves;
    chess::movegen::legalmoves(moves, board);

    if (moves.size() == 0) {
        auto result = board.isGameOver();
        if (result.first == chess::GameResultReason::CHECKMATE) {
            return {chess::Move::NO_MOVE, -MATE_SCORE + depth, 0, 0, -MATE_SCORE + depth};
        }
        return {chess::Move::NO_MOVE, 0, 0, 0, 0};
    }

    std::vector<MoveMetrics> scored_moves;
    for (int i = 0; i < moves.size(); ++i) {
        const auto& m = moves[i];
        
        chess::Board temp = board;
        temp.makeMove(m);
        
        int eval = evaluate_material(temp);
        int risk = calculate_risk(board, m);
        int strategy = calculate_strategy(board, m);
        
        // rbranch = eval + strategy - risk
        int rbranch = eval + strategy - risk;
        
        scored_moves.push_back({m, eval, risk, strategy, rbranch});
    }

    std::sort(scored_moves.begin(), scored_moves.end(), [](const MoveMetrics& a, const MoveMetrics& b) {
        return a.rbranch > b.rbranch;
    });

    if (scored_moves.size() > BRANCH_FACTOR) {
        scored_moves.resize(BRANCH_FACTOR);
    }

    MoveMetrics best_move = {chess::Move::NO_MOVE, -30000, 0, 0, -30000};

    for (auto& ms : scored_moves) {
        board.makeMove(ms.move);
        
        MoveMetrics response = get_best_move_internal(board, depth - 1, -beta, -alpha);
        
        // Инвертируем оценку противника
        response.eval = -response.eval;
        response.risk = response.risk;
        response.strategy = -response.strategy;
        response.rbranch = -response.rbranch;
        
        board.unmakeMove(ms.move);

        // Итоговый rbranch: наш rbranch + ответ противника
        int total_rbranch = ms.rbranch + response.rbranch;
        
        if (total_rbranch > best_move.rbranch) {
            best_move.rbranch = total_rbranch;
            best_move.move = ms.move;
            best_move.eval = ms.eval;
            best_move.risk = ms.risk;
            best_move.strategy = ms.strategy;
        }

        if (best_move.rbranch >= beta) {
            break;
        }
        if (best_move.rbranch > alpha) {
            alpha = best_move.rbranch;
        }
    }

    return best_move;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: ./not-impossible <FEN>" << std::endl;
        return 1;
    }

    std::string fen = argv[1];
    chess::Board board;
    try {
        board = chess::Board(fen);
    } catch (...) {
        std::cerr << "Invalid FEN" << std::endl;
        return 1;
    }

    MoveMetrics best = get_best_move_internal(board, MAX_DEPTH, -30000, 30000);
    
    std::cout << chess::uci::moveToUci(best.move) << std::endl;

    return 0;
}
