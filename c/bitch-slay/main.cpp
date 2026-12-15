// Bitch Slay — 12-й уровень: роутер PvB (пул планов) + UCI-протокол.
//
// База — планёрный поиск Extra Impossible (PvE/PvP/PvB, автор makskok68).
// Третий слот вместо голой риск-таблички занимает четвёртый эксперт —
// Параноик (см. paranoid.cpp); план стал пулом из PLAN_POOL живых веток.
// Личности разложены по файлам: core.cpp (ядро), pve.cpp, pvp.cpp,
// pvb.cpp, paranoid.cpp — этот файл держит роутер и UCI-диалог.
#include <chrono>
#include <iostream>

#include "core.hpp"

using namespace bs;

namespace bs {

RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth) {
    // 1) Роутер: пул жив — плановый ход мгновенно (лучшая покрывающая ветка).
    if (!g_pool.empty()) {
        const PlanLine* best_line = nullptr;
        std::string best_move;
        Movelist ml;
        movegen::legalmoves(ml, board);
        for (const auto& line : g_pool) {
            auto it = line.next.find(board.hash());
            if (it == line.next.end()) continue;
            bool legal = false;
            for (int i = 0; i < ml.size(); ++i) {
                if (uci::moveToUci(ml[i]) == it->second) { legal = true; break; }
            }
            if (!legal) continue;
            if (!best_line || line.score > best_line->score) {
                best_line = &line;
                best_move = it->second;
            }
        }
        if (best_line) {
            const std::string chosen = best_move;
            const std::uint64_t here = board.hash();
            bool stale = false;
            for (const auto& line : g_pool)
                if (!line.next.count(here)) { stale = true; break; }
            if (stale && movetime_ms >= 300) {
                // Несвежие ветки тихо перегенерируются, пока живые играют:
                // "планы на все случаи жизни". Бюджет — половина movetime,
                // снаружи это выглядит как обычный плановый ход.
                std::vector<PlanLine> kept;
                kept.reserve(g_pool.size());
                for (auto& line : g_pool)
                    if (line.next.count(here)) kept.push_back(std::move(line));
                g_pool.clear();
                PoolResult p = build_pool(board, movetime_ms / 2);
                for (auto& line : p.lines) {
                    if (static_cast<int>(kept.size()) >= PLAN_POOL) break;
                    if (!line.next.count(here)) continue;
                    bool dup = false;
                    for (const auto& k : kept)
                        if (k.next.at(here) == line.next.at(here)) { dup = true; break; }
                    if (!dup) kept.push_back(std::move(line));
                }
                g_pool = std::move(kept);
            }
            std::cout << "info depth 0 score cp 0 time 0\n";
            return {chosen, 0};
        }
        // Ни одна ветка не покрывает игру — пул в мусорку, Параноик пересоберёт.
        g_pool.clear();
    }

    clear_caches();
    auto t0 = std::chrono::steady_clock::now();

    // 2) Недоразвитие: Параноик собирает пул из проверенных веток.
    if (in_development(board, board.sideToMove())) {
        PoolResult p = build_pool(board, movetime_ms);
        if (!p.lines.empty() && !p.first.empty()) {
            g_pool = std::move(p.lines);
            std::cout << "info depth 0 score cp 0 time 0\n";
            return {p.first, 0};
        }
    }

    // 3) Полноценная игра: мощный поиск с PST и системой рисков.
    RootResult result{"", 0};

    for (int d = 1; d <= max_depth; ++d) {
        RootResult r = pick_one(board, rng, d);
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

}  // namespace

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
            std::cout << "id name Bitch Slay\n";
            std::cout << "id level slay\n";
            std::cout << "id author makskok68\n";
            std::cout << "uciok\n" << std::flush;
        } else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (cmd == "ucinewgame") {
            clear_caches();
            reset_game_history();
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
                ++g_seen[board.hash()];  // позиция реально встретилась в партии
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
