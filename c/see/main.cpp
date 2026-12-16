// See — ¿¿¿ (C++ движок, Disservin/chess-library, header-only).
//
// Конвейер независимого мышления (по образцу разъединения Bitch Slay):
//   pve.cpp      — PvE строит ветки (4 ply, развитие тегом SEG_DEV);
//                  Саб PvE внутри: слабо — переделывает.
//   pvp.cpp      — PvP достраивает атакой (+2 ply, eval x1.5, шах x2);
//                  Саб PvP внутри: дурит — переделывает только атаку.
//   strategy.cpp — Strategy: приёмка всей готовой ветки (развитие+битва);
//                  Саб Strategy: ниже пола — слабые места на доработку.
//   risk.cpp     — Risk: висяки и маты вдоль ветки; Саб Risk: совсем
//                  плохо — возврат стратегу с пометками; нет согласия —
//                  ветка disputed.
//   eval.cpp     — Eval + Sub Eval: суд спора; не принял — частичная
//                  перегенерация с анти-пометками «как не надо».
//   audit.cpp    — Саб-оценщики: вердикты по позиции, pvp_ask.
//   core.cpp     — ядро: Eval-модуль, score_risk, alpha_beta, сервисы.
//
// Роутер go(): PvE → PvP → Strategy → Risk → (спор?) Eval → выбор лучшей
// ветки (пул лучших в окне POOL_WINDOW). Бюджет — 5 секунд на все про все:
// PvE 35%, PvP 30%, Strategy 15%, Risk 10%, спор и Eval — остаток.
// Когда ветки не сложилось — обычный PvE/PvP модуль (pick_one).
//
// Протокол: полный UCI. Сервер (app.py) сам детектит UCI-handshake
// и зовёт движок как `position fen ...` + `go movetime N` + bestmove.

#include <algorithm>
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

    // 5 секунд на все про все (или меньше, если сервер попросил).
    const long long budget =
        (movetime_ms > 0 && movetime_ms < BUDGET_MS) ? movetime_ms : BUDGET_MS;
    auto stage = [&](int pct) { return budget * pct / 100; };

    std::vector<Line> lines;
    if (pve_build(board, lines, {}, stage(PVE_BUDGET_PCT), elapsed_ms)) {
        pvp_extend(board, lines, {},
                   stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT), elapsed_ms);
        if (!lines.empty()) {
            const int after_strat =
                PVE_BUDGET_PCT + PVP_BUDGET_PCT + STRAT_BUDGET_PCT;
            strategy_review(board, lines, stage(after_strat), elapsed_ms);
            risk_review(board, lines, rng, stage(after_strat + RISK_BUDGET_PCT),
                        elapsed_ms);

            // Суд спора: ветки, по которым Стратег и Risk не сошлись.
            for (Line& line : lines) {
                if (line.disputed && elapsed_ms() < budget)
                    eval_judge(board, line, rng, budget, elapsed_ms);
            }

            lines.erase(std::remove_if(lines.begin(), lines.end(),
                                       [](const Line& l) { return l.seq.empty(); }),
                        lines.end());
            if (!lines.empty()) {
                // Непредсказуемость ¿¿¿: пул лучших в окне POOL_WINDOW,
                // случайный выбор из верхней половины.
                int best = -INF;
                for (const Line& l : lines) best = std::max(best, l.score);
                std::vector<const Line*> top;
                for (const Line& l : lines)
                    if (l.score >= best - POOL_WINDOW) top.push_back(&l);
                std::stable_sort(top.begin(), top.end(),
                                 [](const Line* a, const Line* b) {
                                     return a->score > b->score;
                                 });
                const int pool = std::max(1, static_cast<int>(top.size()) / 2);
                std::uniform_int_distribution<int> dist(0, pool - 1);
                const Line* chosen = top[dist(rng)];
                std::cout << "info depth " << PVE_PLIES + PVP_PLIES << " score cp "
                          << chosen->score << " time " << elapsed_ms() << "\n";
                return {uci::moveToUci(chosen->seq[0]), chosen->score};
            }
        }
    }

    // Обычный PvE/PvP модуль: когда ветки не сложились (мало кандидатов,
    // дедлайн конвейера) — итеративное углубление с пулом лучших.
    RootResult result{"", 0};
    for (int d = 1; d <= max_depth; ++d) {
        if (elapsed_ms() > budget) break;
        RootResult r = pick_one(board, rng, d);
        if (r.uci.empty()) break;
        result = r;
        const long long elapsed = elapsed_ms();
        const int score = r.best_score;
        if (score > MATE_SCORE / 2) {
            std::cout << "info depth " << d << " score mate 1 time " << elapsed << "\n";
        } else {
            std::cout << "info depth " << d << " score cp " << score
                      << " time " << elapsed << "\n";
        }
        if (elapsed > budget / 2) break;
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
