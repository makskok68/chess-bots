// See — ¿¿¿ (C++ движок, Disservin/chess-library, header-only).
//
// Личности-модули (по образцу разъединения Bitch Slay):
//   development.cpp — Развитие: ведёт партию, пока есть что развивать;
//     его саб-оценщик спрашивает у Саб-оценщика PvP «насколько хороша позиция».
//   pve.cpp — Стратег/PvE (Построитель): ветки-кандидаты, 4 ply.
//   pvp.cpp — Стратег/PvP (Проверятель): доводка до DEPTH, атаки/шахи,
//     повышенный eval (x1.5, шахи x2); Саб-оценщик PvP выкидывает дурь.
//   risk.cpp — Risk: риски и выгода готовых веток, спорит со Стратегом
//     через Eval-модуль (перебивает при перевесе ARGUE_MARGIN).
//   core.cpp — ядро: Eval-модуль, score_risk, alpha_beta, обычный поиск.
//
// Роутер go(): Развитие → Стратег (PvE→PvP→саб-оценщик) → Risk → ход.
// Когда стратегии не сложилось — работает обычный PvE/PvP модуль (pick_one):
// итеративное углубление с пулом лучших в окне best-20.
//
// Протокол: полный UCI. Сервер (app.py) сам детектит UCI-handshake
// и зовёт движок как `position fen ...` + `go movetime N` + bestmove.

#include <chrono>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "core.hpp"

using namespace se;

namespace se {

RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth) {
    clear_caches();
    auto t0 = std::chrono::steady_clock::now();
    auto elapsed_ms = [&t0] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - t0)
            .count();
    };

    // 1) Развитие: пока есть что развивать — его сцена.
    if (in_development(board, board.sideToMove())) {
        std::vector<Branch> br;
        if (dev_build(board, br)) {
            RootResult r{uci::moveToUci(br[0].m), br[0].score};
            std::cout << "info depth " << PVE_DEPTH << " score cp " << r.best_score
                      << " time " << elapsed_ms() << "\n";
            return r;
        }
    }

    // 2) Стратег: PvE строит ветки, PvP доводит (повышенный eval), Саб-оценщик
    // PvP выкидывает дурь, Risk выносит вердикт — с правом спора.
    std::vector<Branch> br;
    if (pve_build(board, br)) {
        pvp_deepen(board, br, movetime_ms, elapsed_ms);
        if (!br.empty()) {
            RootResult r{"", 0};
            if (risk_arbitrate(board, br, rng, r)) {
                std::cout << "info depth " << DEPTH << " score cp " << r.best_score
                          << " time " << elapsed_ms() << "\n";
                return r;
            }
        }
    }

    // 3) Обычный PvE/PvP модуль: когда стратегию менять не из чего —
    // итеративное углубление с пулом лучших.
    RootResult result{"", 0};
    for (int d = 1; d <= max_depth; ++d) {
        RootResult r = pick_one(board, rng, d);
        if (r.uci.empty()) break;
        result = r;
        long long elapsed = elapsed_ms();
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

}  // namespace se

int main() {
    std::ios::sync_with_stdio(false);

    std::mt19937 rng(std::random_device{}());
    Board board;  // стартовая позиция

    std::string line;
    while (std::getline(std::cin, line)) {
        // trim
        auto s = line.find_first_not_of(" \t\r\n");
        if (s == std::string::npos) continue;
        auto e = line.find_last_not_of(" \t\r\n");
        std::string body = line.substr(s, e - s + 1);

        std::vector<std::string> tok;
        {
            size_t i = 0;
            while (i < body.size()) {
                while (i < body.size() && body[i] == ' ') ++i;
                size_t j = i;
                while (j < body.size() && body[j] != ' ') ++j;
                if (j > i) tok.push_back(body.substr(i, j - i));
                i = j;
            }
        }
        if (tok.empty()) continue;
        const std::string& cmd = tok[0];

        if (cmd == "uci") {
            std::cout << "id name See\n";
            std::cout << "id level ¿¿¿\n";
            std::cout << "id author makskok68\n";
            std::cout << "uciok\n" << std::flush;
        } else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (cmd == "ucinewgame") {
            clear_caches();
        } else if (cmd == "position") {
            size_t i = 1;
            try {
                if (i < tok.size() && tok[i] == "startpos") {
                    board.setFen(chess::constants::STARTPOS);
                    ++i;
                } else if (i < tok.size() && tok[i] == "fen") {
                    std::string fen;
                    ++i;
                    while (i < tok.size() && tok[i] != "moves") {
                        fen += (fen.empty() ? "" : " ") + tok[i];
                        ++i;
                    }
                    board.setFen(fen);
                }
                if (i < tok.size() && tok[i] == "moves") {
                    ++i;
                    for (; i < tok.size(); ++i) {
                        Move m = uci::uciToMove(board, tok[i]);
                        board.makeMove(m);
                    }
                }
            } catch (const std::exception& ex) {
                std::cerr << "position error: " << ex.what() << "\n";
            }
        } else if (cmd == "go") {
            long long movetime_ms = 0;
            int max_depth = DEPTH;
            for (size_t i = 1; i + 1 < tok.size(); ++i) {
                if (tok[i] == "movetime") movetime_ms = std::atoll(tok[i + 1].c_str());
                if (tok[i] == "depth")    max_depth = std::atoi(tok[i + 1].c_str());
            }
            RootResult r = go(board, rng, movetime_ms, max_depth);
            if (r.uci.empty()) {
                std::cout << "bestmove (none)\n" << std::flush;
            } else {
                std::cout << "bestmove " << r.uci << "\n" << std::flush;
            }
        } else if (cmd == "stop") {
            // поиск синхронный, нечего останавливать
        } else if (cmd == "quit") {
            break;
        }
        // неизвестные команды молча игнорируем (UCI допускает)
    }
    return 0;
}
