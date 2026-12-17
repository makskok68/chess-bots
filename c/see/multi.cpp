// See (¿¿¿) — Multi: второй кризис личности, «последняя надежда».
// Назван так потому, что ближе всех к обычному chess engine и работает,
// когда PvE/PvP сказали «бессильны»: в живом конвейере он даёт 2-3 ветки
// здравого взгляда в общий пул, в мёртвом — его ветки последние перед
// голым поиском. Актёр — Alpha-Beta, псих-модели он не верит: ответ
// противника не предсказывается, а ищется.
// Он строит свои лучшие 10-ply ветки (ответ противника не
// предсказывается псих-моделью, а ищется), сам же оценивает их глазами
// Стратега (audit), неутешительное помечает точечно и чинит вторичным
// Alpha-Beta (перестройка без помеченного хода). После починки Саб
// выносит вердикт; не принял — спор уходит в общий суд Eval.
// Ветки входят в общий пул на правах src "Multi".
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

namespace {

// Ход первого Alpha-Beta: лучший (для нас) или худший (для противника)
// по move_strength. Anti запрещает наши ходы в домене — так вторичный
// Alpha-Beta обходит помеченное неутешительное.
Move ab_move(Board& board, Color us, const std::vector<Note>& anti, bool opp) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    Move best{};
    int bestv = opp ? INF : -INF;
    for (int i = 0; i < ml.size(); ++i) {
        const Move m = ml[i];
        if (!opp) {
            const int tag = (in_development(board, us) && is_developing(board, m, us))
                                ? SEG_DEV : SEG_ATTACK;
            if (is_forbidden(anti, tag, m)) continue;
        }
        const int v = move_strength(board, m, us, 3);
        if (opp ? (v < bestv) : (v > bestv)) {
            bestv = v;
            best = m;
        }
    }
    return best;
}

// Ветка 10-ply ходами Alpha-Beta: наш ход / его лучший ответ, до конца
// бюджета ply. Доска отматывается.
void ab_walk(Board& board, Line& line, Color us, const std::vector<Note>& anti, int plies) {
    for (const Move& m : line.seq) board.makeMove(m);  // доска на конце ветки
    for (int i = static_cast<int>(line.seq.size()); i < plies; ++i) {
        const bool opp = (board.sideToMove() != us);
        const Move m = ab_move(board, us, anti, opp);
        if (m == Move{}) break;  // мат/пат внутри ветки
        const int tag = (in_development(board, us) && is_developing(board, m, us))
                            ? SEG_DEV : SEG_ATTACK;
        board.makeMove(m);
        line.seq.push_back(m);
        if (board.sideToMove() != us) line.tags.push_back(tag);
    }
    for (int j = static_cast<int>(line.seq.size()) - 1; j >= 0; --j)
        board.unmakeMove(line.seq[j]);
}

// Оценка глазами Стратега: audit-вердикты по нашим ходам, итог — цена
// конца ветки минус слабость. Заодно возвращает худший наш ход.
int multi_strategy_walk(Board& board, const Line& line, Color us,
                        Move& worst, int& worst_tag) {
    int worst_p = -1, dev_p = 0, atk_p = 0;
    worst = Move{};
    worst_tag = SEG_ATTACK;
    for (int i = 0; i < static_cast<int>(line.seq.size()); i += 2) {
        const int upto = std::min(i + 1, static_cast<int>(line.seq.size()));
        line_replay(board, line, upto);
        const Verdict v = audit_position(board, us);
        const int p = audit_penalty_full(v);
        for (int j = upto - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
        const int tag = (i / 2 < static_cast<int>(line.tags.size()))
                            ? line.tags[i / 2] : SEG_ATTACK;
        if (tag == SEG_DEV) dev_p += p; else atk_p += p;
        if (p > worst_p) { worst_p = p; worst = line.seq[i]; worst_tag = tag; }
    }
    return line_final_eval(board, line, us) - (dev_p + atk_p) / 2;
}

// Саб Multi: две справки о ветке — сила первого хода и вердикт PvP
// с конца ветки. Тот же приём, что у судьи Eval.
void multi_judge(Board& board, const Line& line, Color us, int& v) {
    if (line.seq.empty()) { v = -INF; return; }
    const int s1 = move_strength(board, line.seq[0], us, 3);
    line_replay(board, line, static_cast<int>(line.seq.size()));
    const int s2 = pvp_ask(board, us, 2);
    for (int j = static_cast<int>(line.seq.size()) - 1; j >= 0; --j)
        board.unmakeMove(line.seq[j]);
    v = (s1 + s2) / 2;
}

}  // namespace

// Последний вдох: даже Multi не построил ветку — один взгляд Alpha-Beta
// на корень, без итераций, пула и случайности. Ход, который меньше всего
// кончится катастрофой.
RootResult multi_last_breath(Board& board) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    Color us = board.sideToMove();
    Move best{};
    int bestv = -INF;
    for (int i = 0; i < ml.size(); ++i) {
        int v;
        board.makeMove(ml[i]);
        if (is_checkmate_after(board)) {
            v = (board.sideToMove() == us) ? -MATE_SCORE : MATE_SCORE;
        } else {
            v = alpha_beta(board, us, DEPTH - 1, -INF, INF);
        }
        board.unmakeMove(ml[i]);
        if (v > bestv) {
            bestv = v;
            best = ml[i];
        }
    }
    return {uci::moveToUci(best), bestv};
}

bool multi_review(Board& board, std::vector<Line>& lines, std::mt19937& rng,
                  long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    (void)rng;
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    // 1) Первый Alpha-Beta: его мнение о корневых ходах.
    int built = 0;
    for (const Move& root : ordered_top(board, ml, BRANCH)) {
        if (elapsed_ms() > deadline_ms || built >= MULTI_LINES) break;
        if (score_risk(board, root) > RISK_CAP) continue;

        Line line;
        line.src = "Multi";
        line.seq.push_back(root);
        line.tags.push_back((in_development(board, us) && is_developing(board, root, us))
                                ? SEG_DEV : SEG_ATTACK);
        ab_walk(board, line, us, {}, LINE_TOTAL_PLIES);
        if (line.seq.size() < 2) continue;

        // 2) Оценка глазами Стратега: худший наш ход по audit-вердиктам.
        Move worst{};
        int worst_tag = SEG_ATTACK;
        int score = multi_strategy_walk(board, line, us, worst, worst_tag);

        // 3) Неутешительно — точечная пометка и вторичный Alpha-Beta.
        if (score < STRAT_MIN && worst != Move{}) {
            Note n;
            n.domain = worst_tag;
            n.bad    = worst;
            n.text   = "мульти: неутешительное место";
            line.notes.push_back(n);
            std::vector<Note> anti2{n};
            Line fixed;
            fixed.src = "Multi";
            ab_walk(board, fixed, us, anti2, LINE_TOTAL_PLIES);
            if (fixed.seq.size() >= 2) line = std::move(fixed);
        }

        // 4) Саб-оценка после оценки; взгляд Стратега не отменяется —
        // итог минимален из двух. Не принял — спор у общего суда.
        int v = 0;
        multi_judge(board, line, us, v);
        int strat = multi_strategy_walk(board, line, us, worst, worst_tag);
        line.score = std::min(v, strat);
        if (line.score < EVAL_MIN) line.disputed = true;

        lines.push_back(std::move(line));
        ++built;
    }
    std::stable_sort(lines.begin(), lines.end(),
                     [](const Line& a, const Line& b) { return a.score > b.score; });
    return !lines.empty();
}

}  // namespace se
