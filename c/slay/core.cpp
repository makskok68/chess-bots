// Slay — ядро: кеши, оценка, риски, поиск (alpha-beta, pick_one). Общее
// для обеих личностей; у базовой Slay свой eval и поиск (slay.cpp).
#include <algorithm>

#include "core.hpp"

namespace slay {

int piece_importance(PieceType pt) {
    switch (pt.internal()) {
        case PieceType::underlying::PAWN:   return 1;
        case PieceType::underlying::KNIGHT: return 3;
        case PieceType::underlying::BISHOP: return 3;
        case PieceType::underlying::ROOK:   return 5;
        case PieceType::underlying::QUEEN:  return 9;
        case PieceType::underlying::KING:   return 100;
        default: return 0;
    }
}

int piece_value(PieceType pt) {
    switch (pt.internal()) {
        case PieceType::underlying::PAWN:   return 100;
        case PieceType::underlying::KNIGHT: return 320;
        case PieceType::underlying::BISHOP: return 330;
        case PieceType::underlying::ROOK:   return 500;
        case PieceType::underlying::QUEEN:  return 900;
        case PieceType::underlying::KING:   return 20000;
        default: return 0;
    }
}

const std::array<bool, 64> CENTER_MASK = [] {
    std::array<bool, 64> m{};
    for (int s : {26, 27, 28, 29, 34, 35, 36, 37}) m[s] = true;
    return m;
}();

bool is_center(Square sq) { return CENTER_MASK[sq.index()]; }

// PST из концепта (Init): индекс 0 = a1 для белых, чёрные зеркалят (i ^ 56).
const std::array<int, 64> PAWN_PST = {{
      0,   0,   0,   0,   0,   0,   0,   0,
     50,  50,  50,  50,  50,  50,  50,  50,
     10,  10,  20,  30,  30,  20,  10,  10,
      5,   5,  10,  25,  25,  10,   5,   5,
      0,   0,   0,  20,  20,   0,   0,   0,
      5,  -5, -10,   0,   0, -10,  -5,   5,
      5,  10,  10, -20, -20,  10,  10,   5,
      0,   0,   0,   0,   0,   0,   0,   0
}};

const std::array<int, 64> KNIGHT_PST = {{
    -50, -40, -30, -30, -30, -30, -40, -50,
    -40, -20,   0,   0,   0,   0, -20, -40,
    -30,   0,  10,  15,  15,  10,   0, -30,
    -30,   5,  15,  20,  20,  15,   5, -30,
    -30,   0,  15,  20,  20,  15,   0, -30,
    -30,   5,  10,  15,  15,  10,   5, -30,
    -40, -20,   0,   5,   5,   0, -20, -40,
    -50, -40, -30, -30, -30, -30, -40, -50
}};

int pst_bonus(PieceType pt, Square sq, bool is_white) {
    int idx = sq.index();
    if (!is_white) idx ^= 56;
    switch (pt.internal()) {
        case PieceType::underlying::PAWN:   return PAWN_PST[idx] / 2;
        case PieceType::underlying::KNIGHT: return KNIGHT_PST[idx];
        default:
            if (is_center(sq)) {
                switch (pt.internal()) {
                    case PieceType::underlying::BISHOP: return 20;
                    case PieceType::underlying::ROOK:   return 10;
                    case PieceType::underlying::QUEEN:  return 15;
                    default: return 0;
                }
            }
            return 0;
    }
}

int eval_material(const Board& board) {
    int score = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE) continue;
        bool is_white = (p.color() == Color::WHITE);
        int val = piece_value(p.type()) + pst_bonus(p.type(), sq, is_white);
        score += is_white ? val : -val;
    }
    return score;
}

// Аналог board.attackers(color, sq) из python-chess
Bitboard get_attackers(const Board& board, Color color, Square sq) {
    Bitboard occ = board.occ();
    Color opp    = opposite(color);
    Bitboard att = 0;
    att |= attacks::pawn(opp, sq)   & board.pieces(PieceType::PAWN, color);
    att |= attacks::knight(sq)      & board.pieces(PieceType::KNIGHT, color);
    att |= attacks::king(sq)        & board.pieces(PieceType::KING, color);
    att |= attacks::bishop(sq, occ) &
           (board.pieces(PieceType::BISHOP, color) | board.pieces(PieceType::QUEEN, color));
    att |= attacks::rook(sq, occ) &
           (board.pieces(PieceType::ROOK, color)   | board.pieces(PieceType::QUEEN, color));
    return att;
}

// Саб-оценщик: разметка позиции для стороны us — где фигуры висят
// (пиздец), где размениваются вниз (хуйня) и где дефицит защиты
// (подкрепить). Статика по всей доске, без перебора — дёшево.
Verdict audit_position(const Board& board, Color us) {
    Verdict v;
    Color them = opposite(us);
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != us) continue;
        if (p.type() == PieceType::KING) continue;
        Bitboard att = get_attackers(board, them, sq);
        if (!att) continue;
        Bitboard def = get_attackers(board, us, sq);
        if (def.count() == 0) {
            ++v.disasters;
            continue;
        }
        int att_min = 1 << 30;
        int att_cnt = 0;
        Bitboard bb = att;
        while (bb) {
            Square s(bb.pop());
            Piece ap = board.at(s);
            if (ap.type() != PieceType::NONE) {
                att_min = std::min(att_min, piece_value(ap.type()));
                ++att_cnt;
            }
        }
        if (att_min < piece_value(p.type())) ++v.bads;
        else if (att_cnt > static_cast<int>(def.count())) ++v.reinforcements;
    }
    return v;
}

int audit_penalty(const Verdict& v) {
    return AUDIT_DISASTER * v.disasters + AUDIT_BAD * v.bads + AUDIT_REINF * v.reinforcements;
}

// Сколько взятий/шахов есть у стороны, которой сейчас ходить (хаос позиции)
int unpredictability_raw(Board& board) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    int count = 0;
    for (int i = 0; i < ml.size(); ++i) {
        if (board.isCapture(ml[i]) || board.givesCheck(ml[i]) != CheckType::NO_CHECK) ++count;
    }
    return count;
}

int score_risk(Board& board, Move move) {
    Piece piece = board.at(move.from());
    if (piece.type() == PieceType::NONE) return LIMIT;
    int imp = piece_importance(piece.type());
    int score = 0;
    Color us   = board.sideToMove();
    Color them = opposite(us);

    Piece captured = board.at(move.to());

    board.makeMove(move);
    {
        Bitboard attackers = get_attackers(board, them, move.to());
        if (attackers) {
            Bitboard defenders = get_attackers(board, us, move.to());
            if (!defenders) {
                // фигура повисает без защиты — риск в полцены фигуры
                score += piece_value(piece.type()) / 2;
            } else {
                int cheapest = 1000;
                Bitboard bb = attackers;
                while (bb) {
                    Square s(bb.pop());
                    Piece ap = board.at(s);
                    if (ap.type() != PieceType::NONE)
                        cheapest = std::min(cheapest, piece_importance(ap.type()));
                }
                score += (imp > cheapest) ? (imp - cheapest) * 2 : 1;
            }
        }
        for (int i = 0; i < 64; ++i) {
            Square sq(i);
            Piece p = board.at(sq);
            if (p.type() == PieceType::NONE) continue;
            if (p.color() == us)             continue;
            if (p.type() == PieceType::KING) continue;
            if (get_attackers(board, us, sq))
                score -= std::max(1, piece_importance(p.type()) / 2);
        }
        score += (unpredictability_raw(board) * UNPRED_WEIGHT) / 2;
    }
    board.unmakeMove(move);

    if (captured.type() != PieceType::NONE)
        score -= piece_importance(captured.type());

    if (piece.type() == PieceType::QUEEN && board.fullMoveNumber() < 8) score += 3;

    std::string u = uci::moveToUci(move);
    bool castle = (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8");
    if (castle) score -= 3;

    // Прогулки короля в дебюте — большой риск (рокировка не считается):
    // у eval нет PST короля, поиск NI-наследия сам тащит короля на d2
    // на мелких глубинах; 1000 сырых = -250cp после /4, из пула выбивает.
    if (piece.type() == PieceType::KING && !castle
        && board.fullMoveNumber() <= OPENING_MAX_MOVE)
        score += 1000;

    // Король гуляет, пока ферзи на доске — риск и после дебюта: в матче
    // со Stockfish король шлёпал g1/h1 13 полуходов подряд (штраф дебюта
    // уже кончился, а анти-шарканье не ловило — противник отвечал всякий
    // раз по-новому), пока рыба бесплатно строила атаку h6-h5-h4.
    if (piece.type() == PieceType::KING && !castle
        && board.fullMoveNumber() <= 30) {
        bool queens_on = false;
        for (int i = 0; i < 64 && !queens_on; ++i) {
            Square sq(i);
            queens_on = (board.at(sq).type() == PieceType::QUEEN);
        }
        if (queens_on) score += 300;
    }

    if (is_center(move.to())) score -= 1;

    if ((piece.type() == PieceType::KNIGHT || piece.type() == PieceType::BISHOP)
        && board.fullMoveNumber() <= 5) {
        int home = (us == Color::WHITE) ? 0 : 7;
        if (static_cast<int>(move.from().rank()) == home) score -= 2;
    }

    return std::max(0, score);
}

// strategy-компонента из концепта: взятия, шах, промоушен, мат
int strategy_bonus(Board& board, Move m) {
    int s = 0;
    if (board.givesCheck(m) != CheckType::NO_CHECK) s += CHECK_BONUS;
    if (m.promotionType() != PieceType::NONE) s += piece_value(m.promotionType()) / 4;
    Piece victim = board.at(m.to());
    if (victim.type() != PieceType::NONE) s += piece_value(victim.type()) / 10;
    return s;
}

int mvv_lva(Board& board, Move m) {
    int s = 0;
    if (board.givesCheck(m) != CheckType::NO_CHECK) s += 100000;
    Piece victim = board.at(m.to());
    if (victim.type() == PieceType::NONE) {
        if (m.promotionType() != PieceType::NONE) s += piece_value(m.promotionType());
        return s;
    }
    Piece attacker = board.at(m.from());
    int v = piece_value(victim.type());
    // LVA не для короля: piece_value(KING)=20000 превращало любое взятие
    // королём в "худший ход позиции", BRANCH его отрезал.
    int a = (attacker.type() != PieceType::NONE &&
             attacker.type() != PieceType::underlying::KING)
                ? piece_value(attacker.type())
                : 0;
    return s + v * 10 - a;
}

std::vector<Move> ordered_top(Board& board, const Movelist& ml, int n) {
    std::vector<std::pair<int, Move>> scored;
    scored.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) scored.emplace_back(mvv_lva(board, ml[i]), ml[i]);
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    int take = std::min<int>(n, static_cast<int>(scored.size()));
    std::vector<Move> out;
    out.reserve(take);
    for (int i = 0; i < take; ++i) out.push_back(scored[i].second);
    return out;
}

// ---- кэши поиска (чистятся на каждом go / ucinewgame) ----

std::unordered_map<std::uint64_t, int> g_leaf;  // стат-оценка листьев: hash -> value

struct TTKey {
    std::uint64_t hash;
    int depth;
    int alpha;
    int beta;
    bool operator==(const TTKey& o) const noexcept {
        return hash == o.hash && depth == o.depth && alpha == o.alpha && beta == o.beta;
    }
};

struct TTKeyHash {
    std::size_t operator()(const TTKey& k) const noexcept {
        std::uint64_t h = k.hash;
        h ^= std::uint64_t(k.depth + 1) * 0x9E3779B97F4A7C15ull;
        h ^= std::uint64_t(k.alpha + INF + 1) * 0xC2B2AE3D27D4EB4Full;
        h ^= std::uint64_t(k.beta + INF + 1) * 0x165667B19E3779F9ull;
        return static_cast<std::size_t>(h);
    }
};

std::unordered_map<TTKey, int, TTKeyHash> g_tt;

// История позиций партии (процесс живёт всю игру, сервер шлёт position
// на каждый ход бота). Ходы, ведущие к уже виденной позиции, штрафуются.
std::unordered_map<std::uint64_t, int> g_seen;

// План (кеш ветки): hash позиции (наш ход) -> плановый ход. Живёт в памяти
// процесса всю партию, сбрасывается на ucinewgame и при сходе противника
// с плана.
std::unordered_map<std::uint64_t, std::string> g_plan;

void clear_caches() {
    g_leaf.clear();
    g_tt.clear();
}

void reset_game_history() {
    g_seen.clear();
    g_plan.clear();
}

int alpha_beta_impl(Board& board, Color perspective, int depth, int alpha, int beta,
                    std::unordered_map<std::uint64_t, int>& path);

int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta,
               std::unordered_map<std::uint64_t, int>& path) {
    // Повтор позиции по пути поиска = ничья: вечные шахы и шарканье
    // не должны выглядеть как преимущество.
    std::uint64_t rep_hash = board.hash();
    auto path_it = path.find(rep_hash);
    if (path_it != path.end()) {
        if (path_it->second == 2) return 0;  // третье повторение в линии
        ++path_it->second;
        int v = alpha_beta_impl(board, perspective, depth, alpha, beta, path);
        --path_it->second;
        return v;
    }
    path.emplace(rep_hash, 1);
    int v = alpha_beta_impl(board, perspective, depth, alpha, beta, path);
    path.erase(rep_hash);
    return v;
}

int alpha_beta_impl(Board& board, Color perspective, int depth, int alpha, int beta,
                    std::unordered_map<std::uint64_t, int>& path) {
    bool chk = board.inCheck();
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) {
        if (chk)
            return (board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE;
        return 0;  // пат
    }

    if (depth == 0) {
        std::uint64_t h = board.hash();
        auto it = g_leaf.find(h);
        if (it != g_leaf.end()) return it->second;
        // eval_material возвращает абсолют ("белые-плюс");
        // знак -> относительное значение для perspective
        int v = eval_material(board) * (perspective == Color::WHITE ? 1 : -1);
        g_leaf[h] = v;
        return v;
    }

    if (board.isInsufficientMaterial()) return 0;

    // В шаховых узлах значение зависит от пути (повтор = 0), поэтому
    // TT там не читаем и не пишем.
    TTKey key{board.hash(), depth, alpha, beta};
    if (!chk) {
        auto cached = g_tt.find(key);
        if (cached != g_tt.end()) return cached->second;
    }

    std::vector<Move> moves = chk ? std::vector<Move>()
                                  : ordered_top(board, ml, BRANCH);
    if (chk) {
        moves.reserve(ml.size());
        for (int i = 0; i < ml.size(); ++i) moves.push_back(ml[i]);
    }

    int value;
    if (board.sideToMove() == perspective) {
        int best = -INF;
        for (Move m : moves) {
            board.makeMove(m);
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta, path);
            board.unmakeMove(m);
            if (v > best) best = v;
            if (best > alpha) alpha = best;
            if (alpha >= beta) break;
        }
        value = best;
    } else {
        int worst = INF;
        for (Move m : moves) {
            board.makeMove(m);
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta, path);
            board.unmakeMove(m);
            if (v < worst) worst = v;
            if (worst < beta) beta = worst;
            if (alpha >= beta) break;
        }
        value = worst;
    }

    if (!chk) g_tt[key] = value;
    return value;
}

bool is_checkmate_after(Board& board) {
    if (!board.inCheck()) return false;
    Movelist ml;
    movegen::legalmoves(ml, board);
    return ml.empty();
}
// Сила хода: полным поиском после его совершения
int move_strength(Board& board, Move m, Color perspective, int depth,
                  std::unordered_map<std::uint64_t, int>& path) {
    board.makeMove(m);
    int s;
    if (is_checkmate_after(board)) {
        s = (board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE;
    } else {
        s = alpha_beta(board, perspective, depth - 1, -INF, INF, path);
    }
    board.unmakeMove(m);
    return s;
}

RootResult pick_one(Board& board, std::mt19937& rng, int depth) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return {"", 0};

    Color our = board.sideToMove();

    std::vector<int> raws;
    raws.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) raws.push_back(score_risk(board, ml[i]));
    std::vector<std::pair<Move, int>> allowed;  // move, raw risk
    for (int i = 0; i < ml.size(); ++i) {
        if (raws[i] <= RISK_CAP)
            allowed.emplace_back(ml[i], raws[i]);
    }
    if (allowed.empty()) {
        std::vector<int> idx(ml.size());
        for (int i = 0; i < (int)idx.size(); ++i) idx[i] = i;
        std::stable_sort(idx.begin(), idx.end(),
                         [&](int a, int b) { return raws[a] < raws[b]; });
        int take = std::min<int>(5, static_cast<int>(idx.size()));
        for (int i = 0; i < take; ++i) allowed.emplace_back(ml[idx[i]], raws[idx[i]]);
    }

    struct Entry { Move m; int risk; int strength; };
    std::vector<Entry> scored;
    int best = -INF;

    std::unordered_map<std::uint64_t, int> path;  // повторы вдоль линии поиска
    path.emplace(board.hash(), 1);

    for (const auto& [m, risk] : allowed) {
        board.makeMove(m);
        int strength;
        if (is_checkmate_after(board)) {
            strength = MATE_SCORE;
        } else {
            int a = (best > -INF) ? best - ALPHA_MARGIN : -INF;
            strength = alpha_beta(board, our, depth - 1, a, INF, path);
            if (strength <= a) {
                // fail-low: истинное значение <= best-21, в пул не попадает
                board.unmakeMove(m);
                continue;
            }
        }
        board.unmakeMove(m);

        // rbranch = eval(поиск) + strategy - risk
        strength += strategy_bonus(board, m);
        strength -= risk / RISK_PENALTY;

        // Анти-шарканье: ход плох, если ответом на него противник возвращает
        // партию в уже виденную позицию (двухплиевый цикл повторений).
        {
            board.makeMove(m);
            Movelist replies;
            movegen::legalmoves(replies, board);
            int worst_seen = 0;
            for (int i = 0; i < replies.size(); ++i) {
                board.makeMove(replies[i]);
                auto seen_it = g_seen.find(board.hash());
                if (seen_it != g_seen.end())
                    worst_seen = std::max(worst_seen, seen_it->second);
                board.unmakeMove(replies[i]);
            }
            board.unmakeMove(m);
            if (worst_seen >= REP_HARD) strength -= 500;
            else strength -= worst_seen * REP_PENALTY;
        }

        scored.push_back({m, risk, strength});
        if (strength > best) best = strength;
    }

    if (scored.empty()) return {"", 0};

    std::vector<Entry> top;
    for (const auto& e : scored)
        if (e.strength >= best - POOL_WINDOW) top.push_back(e);
    std::stable_sort(top.begin(), top.end(),
                     [](const Entry& a, const Entry& b) { return a.risk < b.risk; });
    int pool = std::max(1, static_cast<int>(top.size()) / 2);

    std::uniform_int_distribution<int> dist(0, pool - 1);
    return {uci::moveToUci(top[dist(rng)].m), best};
}

// ---- Планёрный поиск: три алгоритма ----

// Сколько "единиц развития" не выполнено: кони/слоны/ферзь на исходных
// клетках и некоронованный король.
int undeveloped_units(const Board& board, Color us) {
    const int home = (us == Color::WHITE) ? 0 : 7;
    int cnt = 0;
    for (int f = 0; f < 8; ++f) {
        Square sq(home * 8 + f);
        Piece p = board.at(sq);
        if (p.color() != us) continue;
        if (p.type() == PieceType::KNIGHT || p.type() == PieceType::BISHOP ||
            p.type() == PieceType::QUEEN)
            ++cnt;
    }
    Square ksq = board.kingSq(us);
    if (static_cast<int>(ksq.rank()) == home && static_cast<int>(ksq.file()) == 4) ++cnt;
    return cnt;
}

// Режим развития: пока есть что развивать и партия молодая.
bool in_development(const Board& board, Color us) {
    if (board.fullMoveNumber() > OPENING_MAX_MOVE) return false;
    return undeveloped_units(board, us) >= 1;
}

// Развивающий ход: рокировка, вывод коня/слона с начальной горизонтали,
// центральная пешка (c/d/e/f) на четвёртую горизонталь.
bool is_developing(Board& board, Move m, Color us) {
    Piece p = board.at(m.from());
    if (p.type() == PieceType::NONE || p.color() != us) return false;
    std::string u = uci::moveToUci(m);
    if (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8") return true;
    const int home = (us == Color::WHITE) ? 0 : 7;
    if (static_cast<int>(m.from().rank()) != home) return false;
    switch (p.type().internal()) {
        case PieceType::underlying::KNIGHT:
        case PieceType::underlying::BISHOP:
            return true;
        case PieceType::underlying::PAWN: {
            const int fourth = (us == Color::WHITE) ? 3 : 4;
            if (static_cast<int>(m.to().rank()) != fourth) return false;
            const int f = static_cast<int>(m.to().file());
            return f >= 2 && f <= 5;
        }
        default:
            return false;
    }
}

}  // namespace slay
