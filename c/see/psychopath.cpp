// See (¿¿¿) — Psychopath: наблюдатель абонента и модель его логики.
// Движок — процесс на ход, историю ему каждый раз приносит UCI
// `position ... moves ...`: наблюдение честно перепроигрывается из неё,
// так что профиль живёт всю партию. Готовое откладывается в кеш рядом
// с бинарником: наблюдение инкрементальное — движение продолжает
// перепроигрывать только новые ply, старые силы тратятся один раз.
// Между партиями — кешем и божьей помощью. Пока модель не готова — See
// просто смотрит (best_reply как раньше). Готова — ответы противника
// внутри веток отражают то, как ходит ЭТОТ абонент: тягу к его любимым
// категориям ходов и отвращение к тем, что он систематически избегает
// (анти-приколы), помноженные на силу хода.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "core.hpp"

namespace se {

namespace {

PsychProfile g_psych;
std::string g_cache_path;  // пусто — кеш выключен

// Самая дешёвая фигура, атакующая клетку (0 — никто не атакует).
int min_attacker_value(const Board& b, Color by, Square sq) {
    Bitboard att = get_attackers(b, by, sq);
    int best = 0;
    while (!att.empty()) {
        const int idx = att.lsb();
        att.clear(idx);
        const int v = piece_value(b.at(static_cast<Square>(idx)).type());
        if (best == 0 || v < best) best = v;
    }
    return best;
}

std::string cache_dir_of(const std::string& argv0) {
    const size_t slash = argv0.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : argv0.substr(0, slash);
}

void cache_write(const std::string& base_fen, const std::vector<std::string>& moves) {
    if (g_cache_path.empty() || g_psych.seen == 0) return;
    const std::string tmp = g_cache_path + ".tmp." + std::to_string(static_cast<long>(getpid()));
    {
        std::ofstream f(tmp);
        if (!f) return;
        f << "see-psych-cache v2\n";
        f << "base " << base_fen << "\n";
        f << "moves";
        for (const std::string& u : moves) f << ' ' << u;
        f << "\n";
        f << "profile " << g_psych.seen << ' ' << g_psych.hits << ' '
          << g_psych.caps << ' ' << g_psych.checks << ' ' << g_psych.quiet << ' '
          << g_psych.cap_opp << ' ' << g_psych.cap_hit << ' '
          << g_psych.chk_opp << ' ' << g_psych.chk_hit << ' '
          << g_psych.adv_opp << ' ' << g_psych.adv_hit << ' '
          << g_psych.soft_opp << ' ' << g_psych.soft_hit << ' '
          << g_psych.pawn_opp << ' ' << g_psych.pawn_hit << ' '
          << g_psych.rock_opp << ' ' << g_psych.rock_hit << ' '
          << g_psych.sacr_opp << ' ' << g_psych.sacr_hit << ' '
          << g_psych.fear_opp << ' ' << g_psych.fear_res << "\n";
    }
    std::rename(tmp.c_str(), g_cache_path.c_str());
}

// Кеш валиден, если партия та же (база совпала) и наблюдённый префикс —
// в точности префикс принесённой истории. Тогда наблюдение продолжается
// с него, а не с нуля.
bool cache_read(const std::string& base_fen, const std::vector<std::string>& history,
                PsychProfile& prof, std::vector<std::string>& prefix) {
    if (g_cache_path.empty()) return false;
    std::ifstream f(g_cache_path);
    if (!f) return false;
    std::string line;
    if (!std::getline(f, line) || line != "see-psych-cache v2") return false;
    std::string cached_base;
    if (!std::getline(f, line) || line.rfind("base ", 0) != 0) return false;
    cached_base = line.substr(5);
    if (!std::getline(f, line)) return false;
    if (line.rfind("moves", 0) != 0) return false;
    {
        std::istringstream ss(line.substr(5));
        std::string u;
        while (ss >> u) prefix.push_back(u);
    }
    if (!std::getline(f, line) || line.rfind("profile ", 0) != 0) return false;
    {
        std::istringstream ss(line.substr(8));
        long long v[21] = {};
        for (long long& x : v)
            if (!(ss >> x)) return false;
        prof.seen      = static_cast<int>(v[0]);
        prof.hits      = static_cast<int>(v[1]);
        prof.caps      = static_cast<int>(v[2]);
        prof.checks    = static_cast<int>(v[3]);
        prof.quiet     = static_cast<int>(v[4]);
        prof.cap_opp   = static_cast<int>(v[5]);
        prof.cap_hit   = static_cast<int>(v[6]);
        prof.chk_opp   = static_cast<int>(v[7]);
        prof.chk_hit   = static_cast<int>(v[8]);
        prof.adv_opp   = static_cast<int>(v[9]);
        prof.adv_hit   = static_cast<int>(v[10]);
        prof.soft_opp  = static_cast<int>(v[11]);
        prof.soft_hit  = static_cast<int>(v[12]);
        prof.pawn_opp  = static_cast<int>(v[13]);
        prof.pawn_hit  = static_cast<int>(v[14]);
        prof.rock_opp  = static_cast<int>(v[15]);
        prof.rock_hit  = static_cast<int>(v[16]);
        prof.sacr_opp  = static_cast<int>(v[17]);
        prof.sacr_hit  = static_cast<int>(v[18]);
        prof.fear_opp  = static_cast<int>(v[19]);
        prof.fear_res  = static_cast<int>(v[20]);
    }
    if (cached_base != base_fen) return false;
    if (prefix.size() > history.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (prefix[i] != history[i]) return false;
    return true;
}

}  // namespace

void psych_cache_init(const std::string& argv0) {
    g_cache_path = cache_dir_of(argv0) + "/see_psych.cache";
}

void psych_cache_clear() {
    if (!g_cache_path.empty()) std::remove(g_cache_path.c_str());
}

const PsychProfile& psych_profile() { return g_psych; }

void psych_observe(const std::string& base_fen, const std::vector<std::string>& history,
                   Color us, long long deadline_ms,
                   const std::function<long long()>& elapsed_ms) {
    g_psych = PsychProfile{};
    if (history.size() < 2) return;  // не за чем наблюдать

    // Кеш: то же самое наблюдение не платим дважды.
    PsychProfile cached_prof;
    std::vector<std::string> cached_prefix;
    size_t start = 0;
    if (cache_read(base_fen, history, cached_prof, cached_prefix)) {
        g_psych = cached_prof;
        start = cached_prefix.size();
    }

    Board b(base_fen);
    auto jump_to = [&](size_t to) -> bool {
        for (size_t i = 0; i < to; ++i) {
            try {
                const Move m = uci::uciToMove(b, history[i]);
                if (m == Move{}) return false;
                b.makeMove(m);
            } catch (const std::exception&) {
                return false;
            }
        }
        return true;
    };
    if (start > 0 && !jump_to(start)) {  // кеш совпал, но доска не собралась
        g_psych = PsychProfile{};
        start = 0;
        b = Board(base_fen);
    }

    const Color them = opposite(us);
    size_t consumed = start;  // сколько ходов истории перепроиграно (обе стороны)
    for (size_t idx = start; idx < history.size(); ++idx) {
        if (elapsed_ms() > deadline_ms) break;
        if (g_psych.seen >= PSYCH_MAX_PLIES) break;
        const std::string& u = history[idx];
        Move m{};
        try {
            m = uci::uciToMove(b, u);
        } catch (const std::exception&) {
            break;  // история легальной была — но лучше замолчать, чем упасть
        }
        if (m == Move{}) break;
        ++consumed;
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
                 soft_avail = false, rock_avail = false, sacr_avail = false;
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
                if (!b.isCapture(c) && !get_attackers(b, us, c.to()).empty()) {
                    adv_avail = true;
                    // Жертва: тихий ход под бой более дешёвой фигуры.
                    const int mv = piece_value(b.at(c.from()).type());
                    const int lo = min_attacker_value(b, us, c.to());
                    if (lo > 0 && lo < mv) sacr_avail = true;
                }
                if (c.typeOf() == Move::CASTLING) rock_avail = true;
            }
            const bool m_soft = is_cap &&
                [&] {
                    const Piece captured = b.at(m.to());
                    const int cv = captured == Piece::NONE
                                       ? 100 : piece_value(captured.type());
                    return piece_value(b.at(m.from()).type()) > cv + 50;
                }();
            const bool m_adv = !is_cap && !get_attackers(b, us, m.to()).empty();
            const bool m_rock = m.typeOf() == Move::CASTLING;
            const bool m_pawn = b.at(m.from()).type() == PieceType::PAWN;
            const bool m_pawn_safe = m_pawn &&
                                     !get_attackers(b, them, m.to()).empty();
            const bool m_sacr = !is_cap && [&] {
                const int mv = piece_value(b.at(m.from()).type());
                const int lo = min_attacker_value(b, us, m.to());
                return lo > 0 && lo < mv;
            }();

            if (cap_avail)  { ++g_psych.cap_opp;  if (is_cap)  ++g_psych.cap_hit; }
            if (chk_avail)  { ++g_psych.chk_opp;  if (is_chk)  ++g_psych.chk_hit; }
            if (adv_avail)  { ++g_psych.adv_opp;  if (m_adv)   ++g_psych.adv_hit; }
            if (soft_avail) { ++g_psych.soft_opp; if (m_soft)  ++g_psych.soft_hit; }
            if (sacr_avail) { ++g_psych.sacr_opp; if (m_sacr)  ++g_psych.sacr_hit; }
            // Рокировка одноразовая: одна возможность за партию, факт —
            // рокировался, пока право было.
            if (rock_avail && g_psych.rock_opp == 0) g_psych.rock_opp = 1;
            if (m_rock) {
                g_psych.rock_hit = 1;
                g_psych.rock_opp = 1;
            }
            if (m_pawn)     { ++g_psych.pawn_opp; if (m_pawn_safe) ++g_psych.pawn_hit; }
        }
        b.makeMove(m);
        // Страх: у абонента что-то висело — он снизил угрозу или забил?
        if (his_turn && r0 > 0) {
            ++g_psych.fear_opp;
            if (standing_risk(b, them) < r0) ++g_psych.fear_res;
        }
    }
    if (consumed > start || start == 0)
        cache_write(base_fen,
                    std::vector<std::string>(history.begin(),
                                             history.begin() + static_cast<long>(consumed)));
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
    const int rock_w  = pull(PSYCH_ROCK_W,  p.rock_opp, p.rock_hit);
    const int sacr_w  = pull(PSYCH_ADV_W,   p.sacr_opp, p.sacr_hit);
    const int pawn_w  = pull(PSYCH_PAWN_W,  p.pawn_opp, p.pawn_hit);
    const int cap_no   = push(PSYCH_CAP_W,   p.cap_opp, p.cap_hit);
    const int check_no = push(PSYCH_CHECK_W, p.chk_opp, p.chk_hit);
    const int adv_no   = push(PSYCH_ADV_W,   p.adv_opp, p.adv_hit);
    const int rock_no  = push(PSYCH_ROCK_W,  p.rock_opp, p.rock_hit);
    const int sacr_no  = push(PSYCH_ADV_W,   p.sacr_opp, p.sacr_hit);
    const int pawn_no  = push(PSYCH_PAWN_W,  p.pawn_opp, p.pawn_hit);
    const int soft_w   = pull(PSYCH_ADV_W,   p.soft_opp, p.soft_hit);
    const int quiet_w  = pull(PSYCH_QUIET_W,  p.seen,     p.quiet);

    Move best{};
    int bestv = INF;  // противник минимизирует оценку perspective
    for (int i = 0; i < ml.size(); ++i) {
        const Move m = ml[i];
        int v = move_strength(board, m, perspective, PVE_REPLY_D);
        const bool is_cap = board.isCapture(m);
        const bool is_chk = board.givesCheck(m) != CheckType::NO_CHECK;
        if (is_cap) v += cap_no - cap_w;
        if (is_chk) v += check_no - check_w;
        if (!is_cap && !is_chk) v -= quiet_w;  // любит тишину — ждём тишину
        if (!is_cap && !get_attackers(board, perspective, m.to()).empty())
            v += adv_no - adv_w;
        if (m.typeOf() == Move::CASTLING) v += rock_no - rock_w;
        if (board.at(m.from()).type() == PieceType::PAWN) {
            const bool safe = !get_attackers(board, perspective, m.to()).empty();
            v += safe ? -pawn_w : pawn_no;
        }
        if (!is_cap && [&] {
                const int mv = piece_value(board.at(m.from()).type());
                const int lo = min_attacker_value(board, perspective, m.to());
                return lo > 0 && lo < mv;
            }())
            v += sacr_no - sacr_w;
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
