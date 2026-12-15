// Not Impossible — C++ движок, 8-й уровень сложности (Disservin/chess-library).
//
// Концепт из c/not-impossible@Init: rbranch = eval + strategy - risk.
// Философия уровня Extra Hard (система рисков) + усиленная оценка:
//   * PST-таблицы для пешек и коней, центральный бонус остальным фигурам;
//   * strategy-компонент: взятия, шахи (+50), промоушен, мат — добавляется
//     к силе хода на корне (в духе rbranch);
//   * двойной риск-фильтр: сырой риск <= LIMIT (8192) и нормированный
//     риск 0..100 нормируется абсолютом от RISK_CAP = LIMIT/4 (1024/2048);
//   * нормированный риск слегка штрафует силу хода на корне (-risk/4),
//     тихие ходы выигрывают равные по силе;
//   * 8-ply alpha-beta, branch 8 (MVV-LVA + шахи никогда не вырезаются);
//   * непредсказуемость (UNPRED_WEIGHT) внутри score_risk;
//   * пул лучших ходов в окне best-20, сортировка по риску, случайный
//     выбор из верхней половины;
//   * таблица транспозиций + разделяемая альфа на корне (окно best-21).
//
// Протокол: полный UCI. Сервер (app.py) сам детектит UCI-handshake
// и зовёт движок как `position fen ...` + `go movetime N` + bestmove.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "chess.hpp"  // https://github.com/Disservin/chess-library

using namespace chess;

namespace {

constexpr int LIMIT         = 8192;
constexpr int RISK_CAP       = LIMIT / 4;  // абсолютный потолок риска: 1024 (EH) / 2048 (NI)
constexpr int DEPTH         = 8;
constexpr int BRANCH        = 8;
constexpr int UNPRED_WEIGHT = 12;
constexpr int INF           = 1'000'000'000;
constexpr int MATE_SCORE    = 90'000;
constexpr int POOL_WINDOW   = 20;
constexpr int ALPHA_MARGIN  = 21;
constexpr int CHECK_BONUS   = 50;
constexpr int RISK_PENALTY  = 4;  // strength -= norm_risk / RISK_PENALTY

Color opposite(Color c) { return c == Color::WHITE ? Color::BLACK : Color::WHITE; }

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
                // фигура повисает без защиты — риск в полцены фигуры,
                // а не символические imp*4 (из-за этого ферзь «стоил» 36 рисков)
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
    if (u == "e1g1" || u == "e1c1" || u == "e8g8" || u == "e8c8") score -= 3;

    if (is_center(move.to())) score -= 1;

    if ((piece.type() == PieceType::KNIGHT || piece.type() == PieceType::BISHOP)
        && board.fullMoveNumber() <= 5) {
        int home = (us == Color::WHITE) ? 0 : 7;
        if (static_cast<int>(move.from().rank()) == home) score -= 2;
    }

    return std::max(0, score);
}

// 0 — самый спокойный ход позиции, 100 — самый рискованный
// Риск нормируется абсолютом: 100 при сыром риске RISK_CAP (= LIMIT/4).
// Резервовская относительная шкала (min-max по позиции) резала самый
// нервный ход в КАЖДОЙ позиции, даже если он объективно безопасен.
std::vector<int> scale_risks(const std::vector<int>& raws) {
    std::vector<int> out;
    out.reserve(raws.size());
    for (int r : raws)
        out.push_back(std::min(100, (r * 100 + RISK_CAP / 2) / RISK_CAP));
    return out;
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
    // королём в "худший ход позиции", BRANCH его отрезал, и в поиске
    // чёрные не могли съесть коня после Nxf7 (+900 за ферзя d8).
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
// на каждый ход бота). Ходы, ведущие к уже виденной позиции, штрафуются,
// иначе два равных движка шаркают до пятикратного повторения.
std::unordered_map<std::uint64_t, int> g_seen;
constexpr int REP_PENALTY = 150;
constexpr int REP_HARD    = 3;  // столько раз видели — штраф сотнями

void clear_caches() {
    g_leaf.clear();
    g_tt.clear();
}

void reset_game_history() {
    g_seen.clear();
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
        return 0;  // пат (проверяется до depth 0, как в питоне)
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
    // TT там не читаем и не пишем — иначе кэш отравляет соседние subtree.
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

struct RootResult {
    std::string uci;
    int best_score;
};

RootResult pick_one(Board& board, std::mt19937& rng, int depth) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return {"", 0};

    Color our = board.sideToMove();

    std::vector<int> raws;
    raws.reserve(ml.size());
    for (int i = 0; i < ml.size(); ++i) raws.push_back(score_risk(board, ml[i]));
    std::vector<int> risks = scale_risks(raws);

    std::vector<std::pair<Move, int>> allowed;  // move, norm risk
    for (int i = 0; i < ml.size(); ++i) {
        if (raws[i] <= RISK_CAP)
            allowed.emplace_back(ml[i], risks[i]);
    }
    if (allowed.empty()) {
        std::vector<int> idx(ml.size());
        for (int i = 0; i < (int)idx.size(); ++i) idx[i] = i;
        std::stable_sort(idx.begin(), idx.end(),
                         [&](int a, int b) { return raws[a] < raws[b]; });
        int take = std::min<int>(5, static_cast<int>(idx.size()));
        for (int i = 0; i < take; ++i) allowed.emplace_back(ml[idx[i]], risks[idx[i]]);
    }

    struct Entry { Move m; int norm; int strength; };
    std::vector<Entry> scored;
    int best = -INF;

    std::unordered_map<std::uint64_t, int> path;  // повторы вдоль линии поиска
    path.emplace(board.hash(), 1);

    for (const auto& [m, norm] : allowed) {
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
        strength -= norm / RISK_PENALTY;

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

        scored.push_back({m, norm, strength});
        if (strength > best) best = strength;
    }

    if (scored.empty()) return {"", 0};

    std::vector<Entry> top;
    for (const auto& e : scored)
        if (e.strength >= best - POOL_WINDOW) top.push_back(e);
    std::stable_sort(top.begin(), top.end(),
                     [](const Entry& a, const Entry& b) { return a.norm < b.norm; });
    int pool = std::max(1, static_cast<int>(top.size()) / 2);

    std::uniform_int_distribution<int> dist(0, pool - 1);
    return {uci::moveToUci(top[dist(rng)].m), best};
}

RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth) {
    clear_caches();
    auto t0 = std::chrono::steady_clock::now();
    RootResult result{"", 0};

    for (int d = 1; d <= max_depth; ++d) {
        RootResult r = pick_one(board, rng, d);
        if (r.uci.empty()) break;
        result = r;
        long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0)
                                .count();
        int score = r.best_score;
        if (score > MATE_SCORE / 2) {
            std::cout << "info depth " << d << " score mate 1 time " << elapsed << "\n";
        } else {
            std::cout << "info depth " << d << " score cp " << score
                      << " time " << elapsed << "\n";
        }
        if (movetime_ms > 0 && elapsed > movetime_ms / 2) break;
    }
    return result;
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);

    std::mt19937 rng(std::random_device{}());
    Board board;  // стартовая позиция

    std::string line;
    while (std::getline(std::cin, line)) {
        // trim
        auto s = line.find_first_not_of(" \t\r\n");
        if (s == std::string::npos) continue;
        auto e = line.find_last_not_of(" \t\r\n");
        std::string body = line.substr(s, e - s + 1);

        std::vector<std::string> tok;
        {
            size_t i = 0;
            while (i < body.size()) {
                while (i < body.size() && body[i] == ' ') ++i;
                size_t j = i;
                while (j < body.size() && body[j] != ' ') ++j;
                if (j > i) tok.push_back(body.substr(i, j - i));
                i = j;
            }
        }
        if (tok.empty()) continue;
        const std::string& cmd = tok[0];

        if (cmd == "uci") {
            std::cout << "id name Not Impossible\n";
            std::cout << "id level Impossible\n";
            std::cout << "id author makskok68\n";
            std::cout << "uciok\n" << std::flush;
        } else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (cmd == "ucinewgame") {
            clear_caches();
            reset_game_history();
        } else if (cmd == "position") {
            size_t i = 1;
            try {
                if (i < tok.size() && tok[i] == "startpos") {
                    board.setFen(chess::constants::STARTPOS);
                    ++i;
                } else if (i < tok.size() && tok[i] == "fen") {
                    std::string fen;
                    ++i;
                    while (i < tok.size() && tok[i] != "moves") {
                        fen += (fen.empty() ? "" : " ") + tok[i];
                        ++i;
                    }
                    board.setFen(fen);
                }
                if (i < tok.size() && tok[i] == "moves") {
                    ++i;
                    for (; i < tok.size(); ++i) {
                        Move m = uci::uciToMove(board, tok[i]);
                        board.makeMove(m);
                    }
                }
                ++g_seen[board.hash()];  // позиция реально встретилась в партии
            } catch (const std::exception& ex) {
                std::cerr << "position error: " << ex.what() << "\n";
            }
        } else if (cmd == "go") {
            long long movetime_ms = 0;
            int max_depth = DEPTH;
            for (size_t i = 1; i + 1 < tok.size(); ++i) {
                if (tok[i] == "movetime") movetime_ms = std::atoll(tok[i + 1].c_str());
                if (tok[i] == "depth")    max_depth = std::atoi(tok[i + 1].c_str());
            }
            RootResult r = go(board, rng, movetime_ms, max_depth);
            if (r.uci.empty()) {
                std::cout << "bestmove (none)\n" << std::flush;
            } else {
                std::cout << "bestmove " << r.uci << "\n" << std::flush;
            }
        } else if (cmd == "stop") {
            // поиск синхронный, нечего останавливать
        } else if (cmd == "quit") {
            break;
        }
        // неизвестные команды молча игнорируем (UCI допускает)
    }
    return 0;
}
