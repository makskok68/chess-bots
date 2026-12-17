// See — ¿¿¿ (C++ движок, Disservin/chess-library, header-only).
//
// Этот файл — только протокол UCI. Архитектура по файлам:
//   core.hpp/cpp   — ядро: Eval-модуль, score_risk, сервисы конвейера;
//   search.cpp     — поиск: alpha_beta, TT-кеш, фолбэк pick_one;
//   plan_cache.cpp — кеш планов: 5-9 веток между ходами, воскресение,
//                    расклейка мёртвых на пометки «как не надо»;
//   pve.cpp        — PvE: построитель веток + Саб PvE;
//   pvp.cpp        — PvP: достройка атакой + Саб PvP;
//   audit.cpp      — Саб-оценщики: вердикты по позиции, pvp_ask;
//   strategy.cpp   — Strategy: приёмка готовой ветки + Саб Strategy;
//   risk.cpp       — Risk: висяки и маты вдоль ветки + Саб Risk;
//   eval.cpp       — Eval + Sub Eval: суд спора, частичная перегенерация;
//   psychopath.cpp — Psychopath: наблюдатель абонента + модель его ответов;
//   router.cpp     — роутер go(): порядок станций и бюджет 5 секунд.
//
// Протокол: полный UCI. Сервер (app.py) сам детектит UCI-handshake
// и зовёт движок как `position fen ...` + `go movetime N` + bestmove.

#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "core.hpp"

using namespace se;

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);

    psych_cache_init(argc > 0 && argv[0] ? argv[0] : "");

    std::mt19937 rng(std::random_device{}());
    Board board;  // стартовая позиция

    // История партии для Psychopath: база + ходы из последнего `position`.
    std::string hist_base = chess::constants::STARTPOS;
    std::vector<std::string> hist_moves;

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
            plan_cache_clear();
            psych_cache_clear();
        } else if (cmd == "position") {
            size_t i = 1;
            try {
                hist_base = chess::constants::STARTPOS;
                hist_moves.clear();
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
                    hist_base = fen;
                }
                if (i < tok.size() && tok[i] == "moves") {
                    ++i;
                    for (; i < tok.size(); ++i) {
                        Move m = uci::uciToMove(board, tok[i]);
                        board.makeMove(m);
                        hist_moves.push_back(tok[i]);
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
            RootResult r = go(board, rng, movetime_ms, max_depth, hist_base, hist_moves);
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
