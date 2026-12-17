// See (¿¿¿) — PvE, Построитель: собирает ветки-линии (4 ply: наш — ответ —
// наш — ответ), развитие внутри PvE (тег SEG_DEV; спрашивает у Саб-оценщика
// PvP «насколько хороша позиция»). Его Саб-оценщик смотрит готовую ветку:
// слабо — PvE переделывает (ветка-переделка = следующий кандидат, слабая
// ветка остаётся в наборе, но тонет под штрафом).
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

namespace {

struct Cand { Move m; int tag; int risk; int score; };

// Оценка кандидата на нашем ходе: поиск + риск; для развития — бонус
// прогресса и вопрос Саб-оценщику PvP «насколько хороша позиция».
int cand_score(Board& board, Move m, int tag, int risk, Color us, int units_before) {
    int score = move_strength(board, m, us, PVE_REPLY_D) - risk / RISK_PENALTY;
    board.makeMove(m);
    // Ход рискует? Минус ему: что останется под разменом после этого хода.
    const int sr = standing_risk(board, us);
    score -= sr;
    // И что станет с королём: зона, щит, открытые линии — платит риск, не eval.
    score -= king_risk(board, us);
    if (tag == SEG_DEV) {
        std::string u = uci::moveToUci(m);
        if (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8") score += DEV_CASTLE_BONUS;
        const int progress = units_before - undeveloped_units(board, us);
        if (progress > 0) score += progress * DEV_PROGRESS_W;
        // Саб PvE спрашивает у Саб PvP: развиваем фигуру, но позиция провалилась?
        const int asked = pvp_ask(board, us, 2);
        if (asked < DEV_ASK_FLOOR) score -= (DEV_ASK_FLOOR - asked) * 2;
    }
    board.unmakeMove(m);
    return score;
}

// Наш очередной ход внутри ветки: развитие при возможности, иначе лучший ход.
Move our_next(Board& board, Color us, const std::vector<Note>& anti, int& tag) {
    if (in_development(board, us)) {
        const int units_before = undeveloped_units(board, us);
        Movelist ml;
        movegen::legalmoves(ml, board);
        Move best{};
        int bestv = -INF;
        for (int i = 0; i < ml.size(); ++i) {
            Move m = ml[i];
            if (!is_developing(board, m, us)) continue;
            if (is_forbidden(anti, SEG_DEV, m)) continue;
            int r = score_risk(board, m);
            if (r > RISK_CAP) continue;
            int v = cand_score(board, m, SEG_DEV, r, us, units_before);
            if (v > bestv) { bestv = v; best = m; }
        }
        if (bestv > -INF) {
            tag = SEG_DEV;
            return best;
        }
    }
    tag = SEG_ATTACK;
    return best_reply(board, us);  // наша очередь: максимизирует нас
}

// Достраивает ветку до PVE_PLIES с позиции её начала (line.seq уже с ходами).
// Отматывает доску. Ответы противника — лучшее против нас; инвариант: наши
// ходы на чётных индексах seq, у каждого нашего хода не более одного ответа.
void fill_line(Board& board, Line& line, Color us, const std::vector<Note>& anti,
               int pve_plies) {
    for (int i = 0; i < static_cast<int>(line.seq.size()); ++i) board.makeMove(line.seq[i]);
    while (static_cast<int>(line.seq.size()) < pve_plies) {
        Move m{};
        int tag = SEG_ATTACK;
        if (board.sideToMove() == us) {
            m = our_next(board, us, anti, tag);
        } else {
            m = psych_reply(board, us);  // ответ под модель абонента
        }
        if (m == Move{}) break;  // партия кончилась внутри ветки (мат/пат)
        board.makeMove(m);
        line.seq.push_back(m);
        if (board.sideToMove() != us) line.tags.push_back(tag);  // ходили мы
    }
    for (int i = static_cast<int>(line.seq.size()) - 1; i >= 0; --i)
        board.unmakeMove(line.seq[i]);
}

}  // namespace

bool pve_build(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
               const Directive& dir, long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    const int units_before = undeveloped_units(board, us);
    const bool dev_mode = in_development(board, us);

    std::vector<Cand> cands;
    for (int i = 0; i < ml.size(); ++i) {
        Move m = ml[i];
        const int tag = (dev_mode && is_developing(board, m, us)) ? SEG_DEV : SEG_ATTACK;
        if (is_forbidden(anti, tag, m)) continue;
        const int r = score_risk(board, m);
        if (r > RISK_CAP) continue;
        // Вторичный фильтр: кандидат, после которого наш король под огнём,
        // не кандидат вовсе — какой бы выгодный размен он ни сулил.
        board.makeMove(m);
        const int kr = king_risk(board, us);
        board.unmakeMove(m);
        if (kr > KING_RISK_CAP) continue;
        cands.push_back({m, tag, r, cand_score(board, m, tag, r, us, units_before)});
    }
    // Аварийный каркас: в горячей позиции фильтры выбраковывают почти всё.
    // Пасовать фолбэку — терять личность: PvE строит хотя бы 2-ply
    // (ход + ответ) и отдаёт конвейеру — PvP достроит битву, Strategy оценит.
    const bool emergency = static_cast<int>(cands.size()) < DEV_MIN_BRANCH;
    if (cands.empty()) return false;

    std::stable_sort(cands.begin(), cands.end(),
                     [](const Cand& a, const Cand& b) { return a.score > b.score; });

    // Каждому кандидату — своя ветка; Саб PvE приёмкой по позиции конца
    // ветки штрафует слабые: их переделки (следующие кандидаты) поднимаются выше.
    for (const Cand& c : cands) {
        if (elapsed_ms() > deadline_ms) break;
        Line line;
        line.seq.push_back(c.m);
        line.tags.push_back(c.tag);
        fill_line(board, line, us, anti, emergency ? 2 : dir.pve);
        const int n = static_cast<int>(line.seq.size());
        line_replay(board, line, n);
        const Verdict v = audit_position(board, us);
        int final = eval_module(board, us);
        if (board.inCheck()) {
            Movelist eml;
            movegen::legalmoves(eml, board);
            // ветка чётной длины кончается ответом противника: заматованы МЫ —
            // это дно, заматован он — вершина. Знак решает, кто в клетке.
            if (eml.empty()) final = (board.sideToMove() == us) ? -MATE_SCORE : MATE_SCORE;
        }
        for (int j = n - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
        line.score = final - c.risk / RISK_PENALTY - audit_penalty(v) / 2;
        lines.push_back(std::move(line));
        if (static_cast<int>(lines.size()) >= BRANCH) break;
    }

    std::stable_sort(lines.begin(), lines.end(),
                     [](const Line& a, const Line& b) { return a.score > b.score; });
    return !lines.empty();
}

// Переделка развития (зовут Strategy/Risk/Eval): первый ход развития меняется
// на следующий по силе, ветка достраивается заново; атаковая часть, если была,
// восстанавливается через PvP.
bool pve_rework_dev(Board& board, Line& line, const std::vector<Note>& anti, const char* tag) {
    Color us = board.sideToMove();
    int at = -1;
    for (int i = 0; i < static_cast<int>(line.tags.size()); ++i)
        if (line.tags[i] == SEG_DEV) { at = i; break; }
    if (at == -1) return false;

    const int keep = 2 * at;  // первый ход развития — seq[2*at]
    line_replay(board, line, keep);
    std::vector<Note> anti2 = anti;
    anti2.insert(anti2.end(), line.notes.begin(), line.notes.end());

    const int units_before = undeveloped_units(board, us);
    Movelist ml;
    movegen::legalmoves(ml, board);
    Move best{};
    int bestv = -INF;
    for (int i = 0; i < ml.size(); ++i) {
        Move m = ml[i];
        if (!is_developing(board, m, us)) continue;
        if (is_forbidden(anti2, SEG_DEV, m)) continue;
        const int r = score_risk(board, m);
        if (r > RISK_CAP) continue;
        const int v = cand_score(board, m, SEG_DEV, r, us, units_before);
        if (v > bestv) { bestv = v; best = m; }
    }
    for (int j = keep - 1; j >= 0; --j) board.unmakeMove(line.seq[j]);
    if (bestv == -INF) return false;  // альтернативы нет — стратег оставляет как есть

    line.seq.resize(keep);
    line.tags.resize(at);
    line.seq.push_back(best);
    line.tags.push_back(SEG_DEV);
    fill_line(board, line, us, anti2, strategy_directive(board, us).pve);

    bool has_atk = false;
    for (int t : line.tags)
        if (t == SEG_ATTACK) { has_atk = true; break; }
    if (at == 0) line.src = tag;  // первый ход ветки переписан
    if (has_atk) {
        pvp_rework_attack(board, line, anti2, tag);  // восстановить битву после нового развития
    } else {
        line.score = line_final_eval(board, line, us);
    }
    return true;
}

// Достроить короткую ветку до PvE-длины (воскресшие планы кеша, доработки).
void pve_complete(Board& board, Line& line, const std::vector<Note>& anti,
                  const Directive& dir) {
    fill_line(board, line, board.sideToMove(), anti, dir.pve);
}

}  // namespace se
