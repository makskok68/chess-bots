// See (¿¿¿) — Psychopath: наблюдатель абонента и модель его логики.
// Движок — процесс на ход, историю ему каждый раз приносит UCI
// `position ... moves ...`: наблюдение честно перепроигрывается из неё,
// так что профиль живёт всю партию. Между партиями — кешем и божьей помощью.
// Пока модель не готова — See просто смотрит (best_reply как раньше).
// Готова — ответы противника внутри веток отражают то, как ходит ЭТОТ
// абонент: тягу к его любимым категориям ходов и отвращение к тем, что
// он систематически избегает (анти-приколы), помноженные на силу хода.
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
        const bool his_turn = b.sideToMove() == them;
        const int r0 = his_turn ? standing_risk(b, them) : 0;
        if (his_turn) {
            ++g_psych.seen;
            const Move expected = best_reply(b, us);
            if (m == expected) ++g_psych.hits;
            const bool is_cap = b.isCapture(m);
            const bool is_chk = b.givesCheck(m) != CheckType::NO_CHECK;
            if (is_cap) ++g_psych.caps;
            else if (is_chk) ++g_psych.checks;
            else ++g_psych.quiet;

            // Приколы: был ли у абонента выбор категории — и что он выбрал.
            Movelist ml;
            movegen::legalmoves(ml, b);
            bool cap_avail = false, chk_avail = false, adv_avail = false,
                 soft_avail = false;
            for (int i = 0; i < ml.size(); ++i) {
                const Move c = ml[i];
                if (b.isCapture(c)) {
                    cap_avail = true;
                    const Piece captured = b.at(c.to());
                    const int cv = captured == Piece::NONE
                                       ? 100  // взятие на проходе — пешка
                                       : piece_value(captured.type());
                    const int mv = piece_value(b.at(c.from()).type());
                    if (mv > cv + 50) soft_avail = true;
                }
                if (b.givesCheck(c) != CheckType::NO_CHECK) chk_avail = true;
                if (!b.isCapture(c) && !get_attackers(b, us, c.to()).empty())
                    adv_avail = true;
            }
            const bool m_soft = is_cap &&
                [&] {
                    const Piece captured = b.at(m.to());
                    const int cv = captured == Piece::NONE
                                       ? 100 : piece_value(captured.type());
                    return piece_value(b.at(m.from()).type()) > cv + 50;
                }();
            const bool m_adv = !is_cap && !get_attackers(b, us, m.to()).empty();

            if (cap_avail)  { ++g_psych.cap_opp;  if (is_cap)  ++g_psych.cap_hit; }
            if (chk_avail)  { ++g_psych.chk_opp;  if (is_chk)  ++g_psych.chk_hit; }
            if (adv_avail)  { ++g_psych.adv_opp;  if (m_adv)   ++g_psych.adv_hit; }
            if (soft_avail) { ++g_psych.soft_opp; if (m_soft)  ++g_psych.soft_hit; }
        }
        b.makeMove(m);
        // Страх: у абонента что-то висело — он снизил угрозу или забил?
        if (his_turn && r0 > 0) {
            ++g_psych.fear_opp;
            if (standing_risk(b, them) < r0) ++g_psych.fear_res;
        }
    }
}

// Ответ стороны противника (board на её очереди) под модель абонента:
// сила хода плюс его тяга к любимым категориям и отвращение к избегаемым,
// откалиброванные наблюдением. Модель не готова — See ещё смотрит.
Move psych_reply(Board& board, Color perspective) {
    const PsychProfile& p = psych_profile();
    if (!p.ready()) return best_reply(board, perspective);

    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return Move{};

    // Тяга абонента к категории — процент попадания его прикола:
    // брал взятие в 80% случаев -> 80% веса PSYCH_CAP_W.
    // Анти-прикол — зеркально: не шахует ни разу -> полный отврат-вес.
    const auto pull = [](int w, int opp, int hit) {
        return opp >= PSYCH_MIN_OPP ? w * hit / opp : 0;
    };
    const auto push = [](int w, int opp, int hit) {
        if (opp < PSYCH_MIN_OPP) return 0;
        const int avoid = 100 - hit * 100 / opp;  // степень избегания
        return w * avoid / 100;
    };
    const int cap_w   = pull(PSYCH_CAP_W,   p.cap_opp, p.cap_hit);
    const int check_w = pull(PSYCH_CHECK_W, p.chk_opp, p.chk_hit);
    const int adv_w   = pull(PSYCH_ADV_W,   p.adv_opp, p.adv_hit);
    const int cap_no   = push(PSYCH_CAP_W,   p.cap_opp, p.cap_hit);
    const int check_no = push(PSYCH_CHECK_W, p.chk_opp, p.chk_hit);
    const int adv_no   = push(PSYCH_ADV_W,   p.adv_opp, p.adv_hit);
    const int soft_w   = pull(PSYCH_ADV_W,   p.soft_opp, p.soft_hit);

    Move best{};
    int bestv = INF;  // противник минимизирует оценку perspective
    for (int i = 0; i < ml.size(); ++i) {
        const Move m = ml[i];
        int v = move_strength(board, m, perspective, PVE_REPLY_D);
        const bool is_cap = board.isCapture(m);
        const bool is_chk = board.givesCheck(m) != CheckType::NO_CHECK;
        if (is_cap) v += cap_no - cap_w;
        if (is_chk) v += check_no - check_w;
        if (!is_cap && !get_attackers(board, perspective, m.to()).empty())
            v += adv_no - adv_w;
        if (is_cap && soft_w > 0) {
            const Piece captured = board.at(m.to());
            const int cv = captured == Piece::NONE
                               ? 100 : piece_value(captured.type());
            if (piece_value(board.at(m.from()).type()) > cv + 50) v -= soft_w;
        }
        if (v < bestv) { bestv = v; best = m; }
    }
    return best;
}

}  // namespace se
