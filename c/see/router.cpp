// See (¿¿¿) — роутер конвейера. Порядок хода:
//   1) кеш планов: воскресшие ветки Стратег проверяет и достраивает
//      двумя первыми уровнями (PvE — развитие, PvP — битва), слабые
//      места уходят на доработку тем же PvE/PvP;
//   2) свежий конвейер: PvE → PvP (→ Саб-оценщики внутри);
//   3) слияние — планы и новые ветки конкурируют на равных;
//   4) Strategy приёмку уже прошёл, Risk сканит всех, спор — в Eval;
//   5) выбор лучшей ветки (пул в окне POOL_WINDOW, случай из верхней
//      половины) и сохранение набора в кеш планов.
// Бюджет — 5 секунд на все про все: PvE 35%, PvP 30%, Strategy 15%,
// Risk 10%, планы и спор — остальное. Когда ветки не сложились —
// обычный поиск (search.cpp, pick_one).

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iterator>
#include <random>
#include <vector>

#include "core.hpp"

namespace se {

RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth,
              const std::string& base_fen, const std::vector<std::string>& history) {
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

    // Psychopath: наблюдение абонента по истории партии (перепроигрывается
    // каждый ход — движок не помнит ничего, кроме принесённых ходов; что
    // уже_seen, лежит в кеше рядом с бинарником и не платит дважды).
    const long long psych_t0 = elapsed_ms();
    psych_observe(base_fen, history, board.sideToMove(), stage(20), elapsed_ms);
    const long long psych_ms = elapsed_ms() - psych_t0;
    if (std::getenv("SEE_DBG")) {
        const PsychProfile& p = psych_profile();
        std::cout << "info string psych: seen " << p.seen << " точность "
                  << p.accuracy_pct() << "% шум " << p.noise_pct()
                  << "% | берёт " << p.cap_hit << "/" << p.cap_opp
                  << " шахует " << p.chk_hit << "/" << p.chk_opp
                  << " лезет " << p.adv_hit << "/" << p.adv_opp
                  << " жадина " << p.soft_hit << "/" << p.soft_opp
                  << " жертва " << p.sacr_hit << "/" << p.sacr_opp
                  << " страх " << p.fear_res << "/" << p.fear_opp << "\n";
        std::cout << "info string psych: пешки под защитой "
                  << p.pawn_hit << "/" << p.pawn_opp
                  << " рокируется " << p.rock_hit << "/" << p.rock_opp
                  << " | набл. " << psych_ms << "мс"
                  << (p.ready() ? " — модель готова" : " — наблюдаю") << "\n";
    }

    // Анти-знание умерших планов: «как не надо» переживает свои ходы.
    const std::vector<Note> anti = plan_cache_notes();
    // Директива Стратега: как делить бюджет ветки между PvE и PvP.
    const Directive dir = strategy_directive(board, board.sideToMove());

    // 1) Воскрешение планов из кеша.
    std::vector<Line> plans = plan_cache_probe(board);
    if (!plans.empty()) {
        const long long plan_deadline = stage(25);
        for (Line& pl : plans) {
            if (elapsed_ms() > plan_deadline) break;
            if (static_cast<int>(pl.seq.size()) < dir.pve)
                pve_complete(board, pl, anti, dir);  // PvE: достроить развитие
        }
        pvp_extend(board, plans, anti, dir, plan_deadline, elapsed_ms);  // PvP: битва
        strategy_review(board, plans, plan_deadline, elapsed_ms);   // приёмка
    }

    // 2) Свежий конвейер.
    std::vector<Line> lines;
    if (pve_build(board, lines, anti, dir, stage(PVE_BUDGET_PCT), elapsed_ms)) {
        pvp_extend(board, lines, anti, dir,
                   stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT), elapsed_ms);
        if (!lines.empty()) {
            strategy_review(board, lines,
                            stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT + STRAT_BUDGET_PCT),
                            elapsed_ms);
        }
    } else if (pvp_ask(board, board.sideToMove(), 2) >= PVP_TAKEOVER) {
        // PvE пасует (кандидатов нет), но Саб PvP говорит «драться можно»:
        // атакующий забирает все ply с ходу — ветки без фундамента.
        if (pvp_take_all(board, lines, anti, dir,
                         stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT), elapsed_ms) &&
            !lines.empty()) {
            strategy_review(board, lines,
                            stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT + STRAT_BUDGET_PCT),
                            elapsed_ms);
        }
    }

    // 2б) Multi: второй кризис личности — здравый взгляд со стороны.
    // Сам строит (Alpha-Beta), сам чинит (вторичный Alpha-Beta), потом
    // несёт ветки на общую шкалу дома — приёмка Стратега, как у кеша.
    if (elapsed_ms() < budget) {
        std::vector<Line> multi_lines;
        multi_review(board, multi_lines, rng,
                     stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT + STRAT_BUDGET_PCT +
                           RISK_BUDGET_PCT + MULTI_BUDGET_PCT),
                     elapsed_ms);
        if (!multi_lines.empty()) {
            strategy_review(board, multi_lines,
                            stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT + STRAT_BUDGET_PCT +
                                  RISK_BUDGET_PCT + MULTI_BUDGET_PCT),
                            elapsed_ms);
        }
        lines.insert(lines.end(),
                     std::make_move_iterator(multi_lines.begin()),
                     std::make_move_iterator(multi_lines.end()));
    }

    // 3) Слияние и Risk по всем готовым веткам.
    lines.insert(lines.end(), std::make_move_iterator(plans.begin()),
                 std::make_move_iterator(plans.end()));
    std::stable_sort(lines.begin(), lines.end(),
                     [](const Line& a, const Line& b) { return a.score > b.score; });
    if (!lines.empty()) {
        risk_review(board, lines, rng,
                    stage(PVE_BUDGET_PCT + PVP_BUDGET_PCT + STRAT_BUDGET_PCT +
                          RISK_BUDGET_PCT),
                    elapsed_ms);

        // 4) Суд спора: ветки, по которым Стратег и Risk не сошлись.
        for (Line& line : lines) {
            if (line.disputed && elapsed_ms() < budget)
                eval_judge(board, line, rng, budget, elapsed_ms);
        }

        lines.erase(std::remove_if(lines.begin(), lines.end(),
                                   [](const Line& l) { return l.seq.empty(); }),
                    lines.end());
    }

    // 5) Выбор лучшей ветки.
    if (!lines.empty()) {
        if (std::getenv("SEE_DBG")) {
            for (std::size_t i = 0; i < lines.size() && i < 8; ++i) {
                std::cout << "dbg line " << i << " score " << lines[i].score
                          << " src " << lines[i].src << " :";
                for (const Move& m : lines[i].seq) std::cout << " " << uci::moveToUci(m);
                std::cout << "\n";
            }
        }
        plan_cache_save(board, lines);  // кеш планов на следующий ход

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
        std::cout << "info depth " << dir.pve + dir.pvp << " score cp "
                  << chosen->score << " time " << elapsed_ms() << "\n";
        if (std::getenv("SEE_DBG"))
            std::cout << "dbg pick " << uci::moveToUci(chosen->seq[0])
                      << " src " << chosen->src << "\n";
        return {uci::moveToUci(chosen->seq[0]), chosen->score};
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
        if (std::getenv("SEE_DBG"))
            std::cout << "dbg pick " << r.uci << " src поиск\n";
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
