// See (¿¿¿) — Psychopath: наблюдатель абонента и модель его логики.
// Движок — процесс на ход, историю ему каждый раз приносит UCI
// `position ... moves ...`: наблюдение честно перепроигрывается из неё,
// так что профиль живёт всю партию. Между партиями — кешем и божьей помощью.
// Пока модель не готова — See просто смотрит (best_reply как раньше).
// Готова — ответы противника внутри веток отражают то, как ходит ЭТОТ
// абонент: его тягу к взятиям и шахам, помноженную на силу хода.
#include <algorithm>
#include <functional>

#include "core.hpp"

namespace se {

namespace {

PsychProfile g_psych;

}  // namespace

const PsychProfile& psych_profile() { return g_psych; }

void psych_observe(const std::string& base_fen, const std::vector<std::string>& history,
                   Color us, long long deadline_ms,
                   const std::function<long long()>& elapsed_ms) {
    g_psych = PsychProfile{};
    if (history.size() < 2) return;  // не за чем наблюдать

    Board b(base_fen);
    const Color them = opposite(us);
    for (const std::string& u : history) {
        if (elapsed_ms() > deadline_ms) break;
        if (g_psych.seen >= PSYCH_MAX_PLIES) break;
        Move m{};
        try {
            m = uci::uciToMove(b, u);
        } catch (const std::exception&) {
            break;  // история легальной была — но лучше замолчать, чем упасть
        }
        if (m == Move{}) break;
        if (b.sideToMove() == them) {
            ++g_psych.seen;
            const Move expected = best_reply(b, us);
            if (m == expected) ++g_psych.hits;
            if (b.isCapture(m)) ++g_psych.caps;
            else if (b.givesCheck(m) != CheckType::NO_CHECK) ++g_psych.checks;
            else ++g_psych.quiet;

            // Приколы: был ли у абонента выбор категории — и что он выбрал.
            Movelist ml;
            movegen::legalmoves(ml, b);
            bool cap_avail = false, chk_avail = false;
            for (int i = 0; i < ml.size(); ++i) {
                if (b.isCapture(ml[i])) cap_avail = true;
                if (b.givesCheck(ml[i]) != CheckType::NO_CHECK) chk_avail = true;
            }
            if (cap_avail) { ++g_psych.cap_opp; if (b.isCapture(m)) ++g_psych.cap_hit; }
            if (chk_avail) { ++g_psych.chk_opp; if (b.givesCheck(m) != CheckType::NO_CHECK) ++g_psych.chk_hit; }
        }
        b.makeMove(m);
    }
}

// Ответ стороны противника (board на её очереди) под модель абонента:
// сила хода плюс его тяга к взятиям/шахам, откалиброванная наблюдением.
// Модель не готова — See ещё смотрит: чистый best_reply.
Move psych_reply(Board& board, Color perspective) {
    const PsychProfile& p = psych_profile();
    if (!p.ready()) return best_reply(board, perspective);

    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return Move{};

    const int seen = std::max(1, p.seen);
    (void)seen;
    // Тяга абонента к категории — процент попадания его прикола:
    // брал взятие в 80% случаев -> 80% веса PSYCH_CAP_W.
    const int cap_w   = (p.cap_opp >= PSYCH_MIN_OPP)
                            ? PSYCH_CAP_W * p.cap_hit / p.cap_opp : 0;
    const int check_w = (p.chk_opp >= PSYCH_MIN_OPP)
                            ? PSYCH_CHECK_W * p.chk_hit / p.chk_opp : 0;

    Move best{};
    int bestv = INF;  // противник минимизирует оценку perspective
    for (int i = 0; i < ml.size(); ++i) {
        const Move m = ml[i];
        int v = move_strength(board, m, perspective, PVE_REPLY_D);
        if (board.isCapture(m)) v -= cap_w;
        if (board.givesCheck(m) != CheckType::NO_CHECK) v -= check_w;
        if (v < bestv) { bestv = v; best = m; }
    }
    return best;
}

}  // namespace se
