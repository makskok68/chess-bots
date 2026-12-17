// See (¿¿¿) — PvP, Атакующий: принимает от PvE ветку-эстафету (3 ply,
// кончается НАШИМ ходом — угроза на столе) и достраивает битвой: ответ
// противника на угрозу + две волны атаки (наше взятие/шах и ответ
// противника), eval на его этапе весит x1.5, шах x2. Его Саб-оценщик
// проверяет каждую волну: дурит — PvP переделывает только атаковую
// часть, развитие не трогает.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

namespace {

// Одна волна атаки с позиции конца line.seq (board уже на конце): лучшее
// взятие/шах или тихий план + ответ противника. Саб-оценщик: дурь выкидывает.
// Успех — ходы дописаны в line (наш + ответ), а доска ОСТАЁТСЯ на конце
// достройки (волны цепляются; отмотку делает вызывающий). Бонус волны —
// в bonus_out, score считает extend_attack_full.
bool extend_wave(Board& board, Line& line, Color us, const std::vector<Note>& anti,
                 int& bonus_out) {
    if (board.sideToMove() != us) return false;  // наша волна — только наш ход
    std::vector<Move> tries;
    const Move atk = best_attack(board, us);
    if (atk != Move{}) tries.push_back(atk);
    const Move quiet = best_reply(board, us);
    if (quiet != Move{} && quiet != atk) tries.push_back(quiet);
    const Move threat = best_quiet_threat(board, us);
    if (threat != Move{} && threat != atk && threat != quiet)
        tries.push_back(threat);  // тихая угроза: доска молчит — сеть вяжется

    for (const Move m : tries) {
        if (is_forbidden(anti, SEG_ATTACK, m)) continue;
        const int bonus = strategy_bonus(board, m, PVP_CHECK_W);
        board.makeMove(m);
        if (audit_penalty(audit_position(board, us)) >= AUDIT_DISASTER) {
            board.unmakeMove(m);
            continue;  // фигура сразу без защитников — дурь
        }
        Move r = psych_reply(board, us);  // ответ под модель абонента
        if (r != Move{}) {
            board.makeMove(r);
            if (pvp_ask(board, us, 2) < USABLE_MIN) {
                board.unmakeMove(r);
                board.unmakeMove(m);
                continue;  // после лучшего ответа — дно
            }
            // r остаётся применённым: коммит волны
        }
        // r == Move{}: ветка кончается матом/патом — Саб PvP только за

        line.seq.push_back(m);
        line.tags.push_back(SEG_ATTACK);
        if (r != Move{}) line.seq.push_back(r);
        bonus_out = bonus;
        return true;
    }
    return false;
}

// Все волны атаки разом. Эстафета от PvE: его ветка кончается НАШИМ
// ходом (угроза на столе), поэтому PvP начинает с ответа противника на
// эту угрозу, потом волны (наш удар + ответ). Перебирает по волне, пока
// Саб принимает и бюджет ply остаётся; после успеха — цена конца линии
// с весом x1.5.
bool extend_attack_full(Board& board, Line& line, Color us, const std::vector<Note>& anti,
                        int pvp_budget) {
    int budget = pvp_budget;
    int bonus = 0;
    bool any = false;
    bool reply_ply = false;

    if (board.sideToMove() != us) {
        const Move r = psych_reply(board, us);  // эстафета: ответ под модель абонента
        if (r == Move{}) return false;  // партия кончилась на конце PvE
        board.makeMove(r);
        line.seq.push_back(r);
        reply_ply = true;
        --budget;
    }

    while (budget >= 2) {
        int wave_bonus = 0;
        if (!extend_wave(board, line, us, anti, wave_bonus)) break;
        bonus += wave_bonus;
        budget -= 2;
        any = true;
    }
    if (!any) {
        if (reply_ply) {
            // волн не случилось: голый ответ противника — не работа PvP,
            // ветка откатывается к концу PvE как была
            board.unmakeMove(line.seq.back());
            line.seq.pop_back();
        }
        return false;
    }

    // доска уже на конце достроенной линии — цена берётся с неё
    int final = eval_module(board, us);
    if (board.inCheck()) {
        Movelist eml;
        movegen::legalmoves(eml, board);
        // заматованы мы — дно; заматован противник — вершина
        if (eml.empty()) final = (board.sideToMove() == us) ? -MATE_SCORE : MATE_SCORE;
    }
    line.score = (final * PVP_EVAL_W) / 100 + bonus;
    return true;
}

}  // namespace

void pvp_extend(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
                const Directive& dir, long long deadline_ms, const std::function<long long()>& elapsed_ms) {
    Color us = board.sideToMove();
    const int n = std::min<int>(PVP_FINAL, static_cast<int>(lines.size()));
    for (int i = 0; i < n; ++i) {
        if (elapsed_ms() > deadline_ms) break;
        Line& line = lines[i];
        const int n_seq = static_cast<int>(line.seq.size());
        line_replay(board, line, n_seq);
        extend_attack_full(board, line, us, anti, dir.pvp);
        for (int j = static_cast<int>(line.seq.size()) - 1; j >= 0; --j)
            board.unmakeMove(line.seq[j]);
    }
}

// Захват всех ply: PvE в пепелище пасует (кандидатов нет), но Саб PvP
// сказал «драться можно» — PvP строит ветки сам, с ходу: наш атакующий
// ход + полный остаток бюджета волнами. Развития в ветках не будет —
// его в такой позиции уже не спасти, а угроза на столе дороже.
bool pvp_take_all(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
                  const Directive& dir, long long deadline_ms,
                  const std::function<long long()>& elapsed_ms) {
    (void)dir;  // захват — всегда полный остаток ветки, директива не делит
    Color us = board.sideToMove();
    Movelist ml;
    movegen::legalmoves(ml, board);

    for (const Move& m : ordered_top(board, ml, BRANCH)) {
        if (elapsed_ms() > deadline_ms) break;
        if (is_forbidden(anti, SEG_ATTACK, m)) continue;
        const int r = score_risk(board, m);
        if (r > RISK_CAP) continue;
        Line line;
        line.src  = "PvP";
        line.seq.push_back(m);
        line.tags.push_back(SEG_ATTACK);
        board.makeMove(m);
        extend_attack_full(board, line, us, anti, LINE_TOTAL_PLIES - 1);
        for (int j = static_cast<int>(line.seq.size()) - 1; j >= 0; --j)
            board.unmakeMove(line.seq[j]);
        if (line.seq.size() < 2) continue;  // волн не вышло — не ветка
        line.score -= r / RISK_PENALTY;
        lines.push_back(std::move(line));
        if (static_cast<int>(lines.size()) >= BRANCH) break;
    }
    std::stable_sort(lines.begin(), lines.end(),
                     [](const Line& a, const Line& b) { return a.score > b.score; });
    return !lines.empty();
}

// Переделка только PvP-части (зовут PvE/Strategy/Risk/Eval): линия
// укорачивается до первой атаки, битва достраивается заново с учётом
// анти-пометок и накопленных заметок ветки.
bool pvp_rework_attack(Board& board, Line& line, const std::vector<Note>& anti, const char* tag) {
    Color us = board.sideToMove();
    int at = -1;
    for (int i = 0; i < static_cast<int>(line.tags.size()); ++i)
        if (line.tags[i] == SEG_ATTACK) { at = i; break; }
    if (at == -1) return false;  // атаковой части нет — переделывать нечего

    const int keep = 2 * at;  // первая атака — seq[2*at]
    line_replay(board, line, keep);

    const std::vector<Move> old_seq = line.seq;
    const std::vector<int> old_tags = line.tags;
    line.seq.resize(keep);
    line.tags.resize(at);

    std::vector<Note> anti2 = anti;
    anti2.insert(anti2.end(), line.notes.begin(), line.notes.end());

    const int pvp_budget = strategy_directive(board, us).pvp;
    const bool ok = extend_attack_full(board, line, us, anti2, pvp_budget);
    for (int j = static_cast<int>(line.seq.size()) - 1; j >= 0; --j)
        board.unmakeMove(line.seq[j]);
    if (!ok) {
        line.seq = old_seq;   // достроить не вышло — ветка жива, как была
        line.tags = old_tags;
        line.score = line_final_eval(board, line, us);
        return false;
    }
    if (keep == 0) line.src = tag;  // первый ход переписан целиком
    return ok;
}

}  // namespace se
