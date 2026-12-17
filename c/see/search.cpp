// See (¿¿¿) — поиск: alpha_beta с TT-кешем, move_strength, обычный
// PvE/PvP-фолбэк pick_one (пул лучших в окне POOL_WINDOW), сортировка
// ходов (mvv-lva + шахи), бонусы стратегии. Кеши чистятся на каждом
// go / ucinewgame — это поиск, не кеш планов (plan_cache.cpp).
#include <algorithm>
#include <unordered_map>
#include <vector>

#include "core.hpp"

namespace se {

int strategy_bonus(Board& board, Move m, int check_w) {
    int s = 0;
    if (board.givesCheck(m) != CheckType::NO_CHECK) s += 50 * check_w;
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
    // LVA не для короля: piece_value(KING)=20000 превращало взятие королём
    // в худший ход позиции, BRANCH его отрезал — взятия королём невидимы в поиске.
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

void clear_caches() {
    g_leaf.clear();
    g_tt.clear();
}

// Статическая оценка листа: материал плюс стоящий на доске риск того,
// чья очередь не ходит. Кеш по хэшу с солью perspective (оценка зависит
// от того, чьи глаза).
int leaf_eval(Board& board, Color perspective) {
    const std::uint64_t key = board.hash() ^
        (perspective == Color::WHITE ? 0x0ull : 0xA5A5A5A5A5A5A5A5ull);
    auto it = g_leaf.find(key);
    if (it != g_leaf.end()) return it->second;
    int v = eval_module(board, perspective);
    if (board.sideToMove() != perspective)
        v -= standing_risk(board, perspective);  // соперник съест уже следующим ходом
    g_leaf[key] = v;
    return v;
}

// Quiescence: на листьях досчитываем только взятия (и все уходы от шаха),
// иначе поиск глубины 1 заканчивается на чужом взятии без нашего возврата
// и любое развитие выглядит проигрышем материала.
int qsearch(Board& board, Color perspective, int alpha, int beta, int qdepth) {
    const bool chk = board.inCheck();
    const bool maximize = (board.sideToMove() == perspective);
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty())
        return chk ? (maximize ? -MATE_SCORE : MATE_SCORE) : 0;

    if (chk) {
        if (qdepth <= -4) return leaf_eval(board, perspective);  // пол: вечный шах не бесконечен
        // шах: stand-pat нелегален, перебираем все уходы
        int best = maximize ? -INF : INF;
        for (int i = 0; i < ml.size(); ++i) {
            board.makeMove(ml[i]);
            const int v = qsearch(board, perspective, alpha, beta, qdepth - 1);
            board.unmakeMove(ml[i]);
            if (maximize) {
                if (v > best) best = v;
                if (best > alpha) alpha = best;
            } else {
                if (v < best) best = v;
                if (best < beta) beta = best;
            }
            if (alpha >= beta) break;
        }
        return best;
    }

    const int stand = leaf_eval(board, perspective);
    if (qdepth <= 0) return stand;

    // только взятия, старшие сначала
    std::vector<std::pair<int, Move>> caps;
    for (int i = 0; i < ml.size(); ++i)
        if (board.isCapture(ml[i])) caps.emplace_back(mvv_lva(board, ml[i]), ml[i]);
    if (caps.empty()) return stand;
    std::stable_sort(caps.begin(), caps.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });

    int best = stand;
    for (const auto& [score, m] : caps) {
        board.makeMove(m);
        const int v = qsearch(board, perspective, alpha, beta, qdepth - 1);
        board.unmakeMove(m);
        if (maximize) {
            if (v > best) best = v;
            if (best > alpha) alpha = best;
        } else {
            if (v < best) best = v;
            if (best < beta) beta = best;
        }
        if (alpha >= beta) break;
    }
    return best;
}

int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta) {
    bool chk = board.inCheck();
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty())
        return chk ? ((board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE) : 0;

    if (depth == 0)
        return qsearch(board, perspective, alpha, beta, QSEARCH_MAX);

    if (board.isInsufficientMaterial()) return 0;

    TTKey key{board.hash(), depth, alpha, beta};
    auto cached = g_tt.find(key);
    if (cached != g_tt.end()) return cached->second;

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
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta);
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
            int v = alpha_beta(board, perspective, depth - 1, alpha, beta);
            board.unmakeMove(m);
            if (v < worst) worst = v;
            if (worst < beta) beta = worst;
            if (alpha >= beta) break;
        }
        value = worst;
    }

    g_tt[key] = value;
    return value;
}

bool is_checkmate_after(Board& board) {
    if (!board.inCheck()) return false;
    Movelist ml;
    movegen::legalmoves(ml, board);
    return ml.empty();
}

int move_strength(Board& board, Move m, Color perspective, int depth) {
    board.makeMove(m);
    int s;
    if (is_checkmate_after(board)) {
        // Знак по perspective: после makeMove(m) заматована сторона хода.
        s = (board.sideToMove() == perspective) ? -MATE_SCORE : MATE_SCORE;
    } else {
        s = alpha_beta(board, perspective, depth - 1, -INF, INF);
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

    for (const auto& [m, risk] : allowed) {
        board.makeMove(m);
        int strength;
        if (is_checkmate_after(board)) {
            strength = MATE_SCORE;
        } else {
            int a = (best > -INF) ? best - ALPHA_MARGIN : -INF;
            strength = alpha_beta(board, our, depth - 1, a, INF);
            if (strength <= a) {
                // fail-low: истинное значение <= best-21, в пул не попадает
                board.unmakeMove(m);
                continue;
            }
        }
        board.unmakeMove(m);
        strength += strategy_bonus(board, m, 1);
        strength -= risk / RISK_PENALTY;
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

}  // namespace se
