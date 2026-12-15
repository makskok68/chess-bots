// Bitch Slay — Параноик: аудит линий, приколы на переделку, пул планов.
#include <algorithm>
#include <chrono>
#include <iterator>

#include "core.hpp"

namespace bs {

namespace {

    // --- Достроитель линии: продолжение из позиции b2 (наш ход). Каждый
    // плановый ход кешируется, и на узел готовится PREP_REPLIES ответов
    // противника с нашими заготовками — сюрприз соперника ветку не убивает. ---
void extend_line(PlanLine& line, Board& b2, Color us) {
    for (int step = 0; step < PLAN_PLIES / 2; ++step) {
            if (!in_development(b2, us)) break;

            Movelist rml;
            movegen::legalmoves(rml, b2);
            if (rml.empty()) break;
            std::vector<std::pair<int, Move>> reps;  // (сила для нас, ответ)
            std::unordered_map<std::uint64_t, int> pth;
            pth.emplace(b2.hash(), 1);
            for (int i = 0; i < rml.size(); ++i)
                reps.emplace_back(move_strength(b2, rml[i], us, 2, pth), rml[i]);
            std::stable_sort(reps.begin(), reps.end(),
                             [](const auto& a, const auto& b) { return a.first < b.first; });

            // Заготовки на подготовленные ответы противника
            for (int k = 0; k < PREP_REPLIES && k < static_cast<int>(reps.size()); ++k) {
                Board b3 = b2;
                b3.makeMove(reps[k].second);
                if (!in_development(b3, us)) continue;
                Movelist oml;
                movegen::legalmoves(oml, b3);
                if (oml.empty()) continue;
                std::unordered_map<std::uint64_t, int> pth2;
                pth2.emplace(b3.hash(), 1);
                Move ours{};
                int best_ours = -INF;
                bool found = false;
                for (int i = 0; i < oml.size(); ++i) {
                    if (!is_developing(b3, oml[i], us)) continue;
                    int r = score_risk(b3, oml[i]);
                    if (r > RISK_CAP) continue;
                    int v = move_strength(b3, oml[i], us, 2, pth2) - r / RISK_PENALTY;
                    if (v > best_ours) { best_ours = v; ours = oml[i]; found = true; }
                }
                if (found) line.next.emplace(b3.hash(), uci::moveToUci(ours));
            }

            // Основной проход линии — по самому сильному ответу противника
            b2.makeMove(reps[0].second);
            if (!in_development(b2, us)) break;

            Movelist oml;
            movegen::legalmoves(oml, b2);
            if (oml.empty()) break;
            std::unordered_map<std::uint64_t, int> pth2;
            pth2.emplace(b2.hash(), 1);
            Move ours{};
            int best_ours = -INF;
            bool found = false;
            for (int i = 0; i < oml.size(); ++i) {
                if (!is_developing(b2, oml[i], us)) continue;
                int r = score_risk(b2, oml[i]);
                if (r > RISK_CAP) continue;
                int v = move_strength(b2, oml[i], us, 2, pth2) - r / RISK_PENALTY;
                if (v > best_ours) { best_ours = v; ours = oml[i]; found = true; }
            }
            if (!found) break;  // развивать больше нечего — линия закрыта
            line.next.emplace(b2.hash(), uci::moveToUci(ours));
            b2.makeMove(ours);
        }
    }
}

PoolResult build_pool(Board& board, long long movetime_ms) {
    PoolResult out;
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - t0)
            .count();
    };

    Color us = board.sideToMove();

    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return out;

    // --- Алгоритм 1, Построитель (PvE) ---
    std::unordered_map<std::uint64_t, int> path;
    path.emplace(board.hash(), 1);
    std::vector<Branch> branches;
    if (!pve_build(board, path, branches)) return out;  // развивать нечего

    // --- Алгоритм 2, Проверятель (PvP) ---
    pvp_deepen(board, path, branches, movetime_ms, elapsed_ms);

    const int n = std::min<int>(DEV_FINAL, static_cast<int>(branches.size()));
    std::stable_sort(branches.begin(), branches.begin() + n,
                     [](const Branch& a, const Branch& b) { return a.score > b.score; });

    // Саб-оценщик PvP: начальная позиция неюзабельна — переделываем
    // (пул не строится, играет полноценный поиск).
    if (branches[0].score < USABLE_MIN) return out;

    // --- Алгоритм 3, Избиратель (PvB): лучшая ветка держит удар полным поиском? ---
    if (!pvb_verify(board, branches[0].m, movetime_ms, elapsed_ms)) return out;

    // Оригинальные проверенные линии — костяк пула.
    std::vector<PlanLine> lines;
    for (int i = 0; i < n && static_cast<int>(lines.size()) < PLAN_POOL; ++i) {
        PlanLine line;
        line.score = branches[i].score;
        line.next.emplace(board.hash(), uci::moveToUci(branches[i].m));
        Board b2 = board;
        b2.makeMove(branches[i].m);
        extend_line(line, b2, us);
        lines.push_back(std::move(line));
    }
    if (lines.empty()) return out;

    // --- Параноик: аудит вдоль линий, слабые места -> приколы на переделку.
    // Саб-оценщик не даёт дурить: прикол обязан чинить слабое место (аудит
    // узла после него строго чище) — иначе это не патч, а самодурство. ---
    std::vector<PlanLine> toys;
    if (elapsed_ms() < movetime_ms * 2 / 3) {
        for (int li = 0; li < static_cast<int>(lines.size()) &&
                         static_cast<int>(toys.size()) < PARANOID_TOYS; ++li) {
            if (elapsed_ms() > movetime_ms * 9 / 10) break;
            const PlanLine& src = lines[li];
            Board b2 = board;
            auto cur = src.next.find(b2.hash());
            int walked = 0;
            while (cur != src.next.end() && walked <= PLAN_PLIES) {
                if (elapsed_ms() > movetime_ms * 9 / 10) break;
                ++walked;
                Move ours;
                try { ours = uci::uciToMove(b2, cur->second); }
                catch (const std::exception&) { break; }
                b2.makeMove(ours);

                Movelist rml;
                movegen::legalmoves(rml, b2);
                if (rml.empty()) break;
                std::unordered_map<std::uint64_t, int> pth;
                pth.emplace(b2.hash(), 1);
                Move reply{};
                int worst = INF;
                for (int i = 0; i < rml.size(); ++i) {
                    int v = move_strength(b2, rml[i], us, 2, pth);
                    if (v < worst) { worst = v; reply = rml[i]; }
                }
                b2.makeMove(reply);
                if (!in_development(b2, us)) break;

                auto planned = src.next.find(b2.hash());
                if (planned == src.next.end()) break;

                // Слабое место: узел после ожидаемого ответа грязный по аудиту.
                Verdict spot = audit_position(b2, us);
                if (audit_penalty(spot) >= PARANOID_WEAK) {
                    int planned_score = -INF;
                    {
                        Move pm;
                        try { pm = uci::uciToMove(b2, planned->second); }
                        catch (const std::exception&) { break; }
                        int r = score_risk(b2, pm);
                        std::unordered_map<std::uint64_t, int> pth2;
                        pth2.emplace(b2.hash(), 1);
                        planned_score = move_strength(b2, pm, us, 2, pth2) - r / RISK_PENALTY;
                    }

                    // Приколы: альтернативные ходы вместо планового
                    Movelist oml;
                    movegen::legalmoves(oml, b2);
                    std::vector<std::pair<int, Move>> alts;  // (оценка, ход)
                    for (int i = 0; i < oml.size(); ++i) {
                        if (uci::moveToUci(oml[i]) == planned->second) continue;
                        int r = score_risk(b2, oml[i]);
                        if (r > RISK_CAP) continue;
                        std::unordered_map<std::uint64_t, int> pth2;
                        pth2.emplace(b2.hash(), 1);
                        int sc = move_strength(b2, oml[i], us, 2, pth2) - r / RISK_PENALTY;
                        if (sc >= planned_score - PARANOID_DROP) alts.emplace_back(sc, oml[i]);
                    }
                    std::stable_sort(alts.begin(), alts.end(),
                                     [](const auto& a, const auto& b) { return a.first > b.first; });

                    for (int a = 0; a < static_cast<int>(alts.size()) &&
                                    static_cast<int>(toys.size()) < PARANOID_TOYS; ++a) {
                        Board b3 = b2;
                        b3.makeMove(alts[a].second);
                        // Саб-оценщик Параноика: прикол должен починить узел
                        Movelist rml2;
                        movegen::legalmoves(rml2, b3);
                        bool fixed = false;
                        if (!rml2.empty()) {
                            std::unordered_map<std::uint64_t, int> pth3;
                            pth3.emplace(b3.hash(), 1);
                            Move r2{};
                            int worst2 = INF;
                            for (int i = 0; i < rml2.size(); ++i) {
                                int v = move_strength(b3, rml2[i], us, 2, pth3);
                                if (v < worst2) { worst2 = v; r2 = rml2[i]; }
                            }
                            b3.makeMove(r2);
                            fixed = audit_penalty(audit_position(b3, us)) < audit_penalty(spot);
                            b3.unmakeMove(r2);
                        }
                        if (!fixed) continue;  // не починил — не дури

                        PlanLine toy;
                        toy.score = src.score - (planned_score - alts[a].first);
                        toy.next.insert(src.next.begin(), src.next.end());
                        toy.next[b2.hash()] = uci::moveToUci(alts[a].second);
                        extend_line(toy, b3, us);
                        toys.push_back(std::move(toy));
                        break;  // одно слабое место — один прикол
                    }
                }

                cur = src.next.find(b2.hash());
            }
        }
        lines.insert(lines.end(), std::make_move_iterator(toys.begin()),
                     std::make_move_iterator(toys.end()));
    }

    // --- Сборка пула: самые объективно лучшие ветки ---
    std::stable_sort(lines.begin(), lines.end(),
                     [](const PlanLine& a, const PlanLine& b) { return a.score > b.score; });
    if (static_cast<int>(lines.size()) > PLAN_POOL)
        lines.erase(lines.begin() + PLAN_POOL, lines.end());
    out.lines = std::move(lines);
    if (!out.lines.empty()) out.first = out.lines[0].next.at(board.hash());
    return out;
}
}  // namespace bs
