// Extra Impossible — C++ движок, 10-й уровень сложности (Disservin/chess-library).
//
// Планёрный поиск из трёх алгоритмов (связка PvE/PvP/PvB: PvE — развитие,
// PvP — игра против противника, PvB — Brain, Избиратель; автор makskok68):
//   1. Построитель (лёгкий, только развитие): 6 веток из развивающих
//      ходов, 4 ply от корня — линия всегда кончается ходом противника
//      (полная линия за чёрных — 5 ply в счёте игры, с уже сыгранным
//      ходом белых);
//   2. Проверятель (мощный): лучшие 3 ветки углубляются ещё на столько же
//      ply (итого 8) с полноценной оценкой — PST + система рисков;
//   3. Избиратель (самый важный): быстрый мат приоритетнее медленного,
//      затем лучшая позиция; выбранную ветку он не принимает на веру,
//      а перепроверяет полноценным поиском и кеширует как план.
// Дальше всё идёт по плану: знакомая позиция (hash) — плановый ход
// мгновенно, экономия вычислений; противник сошёл с плана или линия
// отыграна до конца — план сбрасывается, и цепочка запускается заново
// с текущего FEN. Второй алгоритм, почувствовав недоразвитие, снова
// вызывает первого.
//   * риск-фильтр: сырой риск <= RISK_CAP = LIMIT/4 (2048), риск в сырых
//     единицах (важность фигуры);
//   * rbranch = eval + strategy - risk (PST-таблицы, шах +50, взятия/10);
//   * пул лучших ходов в окне best-20, сортировка по риску, случайный
//     выбор из верхней половины;
//   * таблица транспозиций + разделяемая альфа на корне (окно best-21);
//   * саб-оценщики этапов (EI): лёгкие оценщики на выходе каждого этапа,
//     не по ply. Саб-оценщик PvE размечает ветки (где хуйня, где пиздец,
//     что подкрепить), и PvE переделывает; его вердикт о "начальной"
//     позиции слушает саб-оценщик PvP (насколько неюзабельно — переделка);
//     PvP сам доводит 3 ветки, его саб-оценщик берёт самую перспективную;
//     Mover (PvB) играет по плану без новых проверок — по цепочке их уже
//     достаточно.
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
constexpr int RISK_CAP       = LIMIT / 4;  // абсолютный потолок риска
constexpr int DEPTH         = 10;  // чётная: линия всегда кончается ходом противника
constexpr int BRANCH        = 8;
constexpr int UNPRED_WEIGHT = 12;
constexpr int INF           = 1'000'000'000;
constexpr int MATE_SCORE    = 90'000;
constexpr int POOL_WINDOW   = 20;
constexpr int ALPHA_MARGIN  = 21;
constexpr int CHECK_BONUS   = 50;
constexpr int RISK_PENALTY  = 4;  // strength -= raw_risk / RISK_PENALTY

// Планёрный поиск
constexpr int DEV_BRANCH       = 6;   // Построитель: 6 веток
constexpr int DEV_FINAL        = 3;   // Проверятель: лучшие 3
constexpr int PLAN_PLIES       = 8;   // длина плановой линии (наши ходы)
constexpr int PLAN_TOLERANCE   = 120; // Избиратель: план хуже лучшего на >= столько cp — в мусор
constexpr int OPENING_MAX_MOVE = 12;  // после этого хода развитие — не его работа

// Саб-оценщики: штрафы за вердикты по ветке
constexpr int AUDIT_DISASTER  = 500;  // фигура висит без единого защитника
constexpr int AUDIT_BAD       = 150;  // атакующий дешевле атакуемой (размен вниз)
constexpr int AUDIT_REINF     = 30;   // ценных фигур с дефицитом защиты
constexpr int USABLE_MIN      = -200; // начальная позиция хуже — план неюзабелен

// ---- Slay: базовая личность (без eval-страха и без системы рисков) ----
constexpr int SLAY_DEPTH      = 4;    // чётная: линия всегда кончается ходом противника
constexpr int SLAY_MATERIAL_W = 100;  // материал / 100: знает цены, вес грошовый
constexpr int KING_PRESSURE   = 40;   // за каждую атаку на чужого короля
constexpr int SLAY_CHECK_BONUS = 60;  // шах — это контент
constexpr int SLAY_REP_PENALTY = 150; // скучаю-детектор (повтор = повтор контента)
constexpr int SLAY_NODE_CAP   = 200000; // потолок узлов за один go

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

// Саб-оценщик: разметка позиции для стороны us — где фигуры висят
// (пиздец), где размениваются вниз (хуйня) и где дефицит защиты
// (подкрепить). Статика по всей доске, без перебора — дёшево.
struct Verdict {
    int disasters = 0;
    int bads = 0;
    int reinforcements = 0;
};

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
constexpr int REP_PENALTY = 150;
constexpr int REP_HARD    = 3;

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

// ---- Раздвоение личности ----
// Базовая Slay — охота без страха; вторая личность — честный Extra Impossible.
// Ролл один на партию: при первом go после ucinewgame, AUTO = 30% на EI.
enum class Persona { AUTO, SLAY, EI };
Persona g_persona  = Persona::AUTO;
Persona g_active   = Persona::SLAY;
bool    g_decided  = false;
long long g_slay_nodes = 0;

void decide_persona(std::mt19937& rng) {
    if (g_decided) return;
    if (g_persona == Persona::EI)        g_active = Persona::EI;
    else if (g_persona == Persona::SLAY) g_active = Persona::SLAY;
    else {
        std::uniform_int_distribution<int> roll(0, 99);
        g_active = (roll(rng) < 30) ? Persona::EI : Persona::SLAY;
        std::cout << "info string personality "
                  << (g_active == Persona::EI ? "ei" : "slay") << "\n";
    }
    g_decided = true;
}

struct RootResult {
    std::string uci;
    int best_score;
};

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

// План: hash позиции (наш ход) -> плановый ход (объявлен в блоке кешей).

struct Plan {
    bool valid = false;
    std::string first;
    std::unordered_map<std::uint64_t, std::string> next;
};

Plan build_plan(Board& board, long long movetime_ms) {
    Plan plan;
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - t0)
            .count();
    };

    Color us = board.sideToMove();

    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return plan;

    // --- Алгоритм 1, Построитель: 6 веток из развивающих ходов ---
    // Глубина 4 ply от корня для обоих цветов: линия всегда кончается
    // ходом противника (за белых б-ч-б-ч, за чёрных ч-б-ч-б; полная линия
    // за чёрных — 5 ply в счёте игры, вместе с уже сыгранным ходом белых).
    const int dev_depth = 4;

    std::vector<std::pair<Move, int>> cands;  // ход, сырой риск
    for (int i = 0; i < ml.size(); ++i) {
        if (!is_developing(board, ml[i], us)) continue;
        int r = score_risk(board, ml[i]);
        if (r <= RISK_CAP) cands.emplace_back(ml[i], r);
    }
    if (cands.size() < 2) return plan;  // развивать нечего — работает второй алгоритм

    std::unordered_map<std::uint64_t, int> path;
    path.emplace(board.hash(), 1);

    struct Branch { Move m; int risk; int score; };
    std::vector<Branch> branches;
    branches.reserve(cands.size());
    for (const auto& [m, r] : cands)
        branches.push_back({m, r,
                            move_strength(board, m, us, dev_depth, path) - r / RISK_PENALTY});

    // Саб-оценщик PvE: где хуйня, где пиздец, что подкрепить —
    // переделываем раскладку до отбора шестёрки.
    for (auto& br : branches) {
        board.makeMove(br.m);
        Verdict v = audit_position(board, us);
        board.unmakeMove(br.m);
        br.score -= audit_penalty(v);
    }

    std::stable_sort(branches.begin(), branches.end(),
                     [](const Branch& a, const Branch& b) { return a.score > b.score; });
    if (static_cast<int>(branches.size()) > DEV_BRANCH)
        branches.erase(branches.begin() + DEV_BRANCH, branches.end());

    // --- Алгоритм 2, Проверятель: лучшие 3 ветки углубляются ещё на
    // столько же ply (итого 8), итеративно, с защитой по времени ---
    const int n = std::min<int>(DEV_FINAL, static_cast<int>(branches.size()));
    for (int i = 0; i < n; ++i) {
        for (int d = dev_depth + 1; d <= 2 * dev_depth; ++d) {
            branches[i].score =
                move_strength(board, branches[i].m, us, d, path) - branches[i].risk / RISK_PENALTY;
            if (elapsed_ms() > movetime_ms / 3) break;
        }
        if (elapsed_ms() > movetime_ms / 2) break;
    }

    // Саб-оценщик PvP: доведённые ветки на юзабельность — позиция после
    // хода и после лучшего ответа противника.
    for (int i = 0; i < n; ++i) {
        board.makeMove(branches[i].m);
        Verdict v1 = audit_position(board, us);
        Verdict v2;
        Movelist rml;
        movegen::legalmoves(rml, board);
        if (!rml.empty()) {
            std::unordered_map<std::uint64_t, int> pth;
            pth.emplace(board.hash(), 1);
            Move reply{};
            int worst = INF;
            bool have = false;
            for (int j = 0; j < rml.size(); ++j) {
                int val = move_strength(board, rml[j], us, 2, pth);
                if (val < worst) { worst = val; reply = rml[j]; have = true; }
            }
            if (have) {
                board.makeMove(reply);
                v2 = audit_position(board, us);
                board.unmakeMove(reply);
            }
        }
        board.unmakeMove(branches[i].m);
        branches[i].score -= audit_penalty(v1) + audit_penalty(v2);
    }

    Move chosen = branches[0].m;
    int chosen_score = branches[0].score;
    for (int i = 1; i < n; ++i) {
        if (branches[i].score > chosen_score) {
            chosen_score = branches[i].score;
            chosen = branches[i].m;
        }
    }

    // Саб-оценщик PvP: начальная позиция неюзабельна — переделываем
    // (план не строится, играет полноценный поиск).
    if (chosen_score < USABLE_MIN) return plan;

    // --- Алгоритм 3, Избиратель: не верит некешированной ветке на слово,
    // перепроверяет её полноценным поиском по всем ходам позиции ---
    const int verify_depth = (movetime_ms >= 1500) ? 5 : 3;
    std::unordered_map<std::uint64_t, int> vpath;
    vpath.emplace(board.hash(), 1);
    const int chosen_v = move_strength(board, chosen, us, verify_depth, vpath);
    int best_v = chosen_v;  // ветка конкурирует сама с собой: пустой пул альтернатив не проходит проверку через -INF
    for (int i = 0; i < ml.size(); ++i) {
        if (score_risk(board, ml[i]) > RISK_CAP) continue;
        best_v = std::max(best_v, move_strength(board, ml[i], us, verify_depth, vpath));
        if (elapsed_ms() > movetime_ms * 2 / 3) break;
    }
    if (best_v - chosen_v > PLAN_TOLERANCE) return plan;  // ветка не тянет — план отвергнут

    // --- Кеш плана: линия из shallow-ответов противника и наших ходов ---
    plan.valid = true;
    plan.first = uci::moveToUci(chosen);
    plan.next.emplace(board.hash(), plan.first);

    Board b2 = board;
    b2.makeMove(chosen);
    for (int step = 0; step < PLAN_PLIES / 2; ++step) {
        if (!in_development(b2, us)) break;

        Movelist rml;
        movegen::legalmoves(rml, b2);
        if (rml.empty()) break;
        std::unordered_map<std::uint64_t, int> pth;
        pth.emplace(b2.hash(), 1);
        Move reply{};
        int worst = INF;
        bool have = false;
        for (int i = 0; i < rml.size(); ++i) {
            int v = move_strength(b2, rml[i], us, 2, pth);
            if (v < worst) { worst = v; reply = rml[i]; have = true; }
        }
        if (!have) break;
        b2.makeMove(reply);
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
        if (!found) break;  // развивать больше нечего — план закрыт
        plan.next.emplace(b2.hash(), uci::moveToUci(ours));
        b2.makeMove(ours);
    }
    return plan;
}

// ---- Базовая Slay: охота ----

// Материал стороны, чистые цены, без PST (PST уволен вместе со страхом).
int mat_sum(const Board& board, Color color) {
    int s = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE) continue;
        if (p.color() == color && p.type() != PieceType::KING)
            s += piece_value(p.type());
    }
    return s;
}

// Жирность позиции для side: цены чужих фигур под ударом + давление на короля.
// Цены здесь — меню, а не счёт: атаковать дорогое = iconic.
int hunt_score(const Board& board, Color side) {
    Color them = opposite(side);
    int s = 0;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != them) continue;
        Bitboard att = get_attackers(board, side, sq);
        if (!att) continue;
        if (p.type() == PieceType::KING) {
            s += att.count() * KING_PRESSURE;
        } else {
            s += piece_value(p.type()) / 2;
        }
    }
    return s;
}

// Оценка листа с точки зрения our. Материал — грошовый тай-брейк.
int slay_eval(Board& board, Color our) {
    Color them = opposite(our);
    int s = hunt_score(board, our) - hunt_score(board, them);
    if (board.sideToMove() == them && board.inCheck()) s += SLAY_CHECK_BONUS;
    s += (mat_sum(board, our) - mat_sum(board, them)) / SLAY_MATERIAL_W;
    return s;
}

// Минимакс на 4 ply: наши ходы максимизируют вайб, противник — минимизирует.
int slay_search(Board& board, Color our, int depth, int alpha, int beta) {
    if (depth == 0 || ++g_slay_nodes > SLAY_NODE_CAP) return slay_eval(board, our);
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty())
        return board.inCheck()
                   ? (board.sideToMove() == our ? -MATE_SCORE : MATE_SCORE)
                   : 0;
    std::vector<Move> ordered = ordered_top(board, ml, static_cast<int>(ml.size()));
    bool maximize = (board.sideToMove() == our);
    int best = maximize ? -INF : INF;
    for (Move m : ordered) {
        board.makeMove(m);
        int s = slay_search(board, our, depth - 1, alpha, beta);
        board.unmakeMove(m);
        if (maximize) {
            if (s > best) best = s;
            if (best > alpha) alpha = best;
        } else {
            if (s < best) best = s;
            if (best < beta) beta = best;
        }
        if (beta <= alpha) break;
    }
    return best;
}

// Выбор хода базовой Slay: максимум вайба, детерминированный (тай-брейк —
// порядок mvv-lva, то есть самая жирная цель). Никакого пула, никакого риска.
RootResult slay_pick(Board& board, int depth) {
    Movelist ml;
    movegen::legalmoves(ml, board);
    if (ml.empty()) return {"", 0};
    Color our = board.sideToMove();
    std::vector<Move> ordered = ordered_top(board, ml, static_cast<int>(ml.size()));

    Move bestm = ordered[0];
    int best = -INF;
    for (Move m : ordered) {
        board.makeMove(m);
        int strength;
        if (is_checkmate_after(board)) {
            strength = MATE_SCORE;
        } else {
            strength = slay_search(board, our, depth - 1, -INF, INF);
        }
        board.unmakeMove(m);

        strength += strategy_bonus(board, m);

        // Скучаю-детектор: ход плох, если противник в ответ может вернуть
        // партию в уже виденную позицию. Не страх — презрение к повторам.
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
            else strength -= worst_seen * SLAY_REP_PENALTY;
        }

        if (strength > best) { best = strength; bestm = m; }
    }
    return {uci::moveToUci(bestm), best};
}

RootResult slay_go(Board& board, long long movetime_ms) {
    clear_caches();
    g_slay_nodes = 0;
    auto t0 = std::chrono::steady_clock::now();
    RootResult result{"", 0};
    for (int d = 2; d <= SLAY_DEPTH; d += 2) {
        RootResult r = slay_pick(board, d);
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

RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth) {
    // 1) Избиратель: всё идёт по плану — плановый ход мгновенно.
    if (!g_plan.empty()) {
        auto it = g_plan.find(board.hash());
        if (it != g_plan.end()) {
            Movelist ml;
            movegen::legalmoves(ml, board);
            for (int i = 0; i < ml.size(); ++i) {
                if (uci::moveToUci(ml[i]) == it->second) {
                    std::cout << "info depth 0 score cp 0 time 0\n";
                    return {it->second, 0};
                }
            }
        }
        // противник сошёл с плана или линия отыграна — план в мусорку
        g_plan.clear();
    }

    clear_caches();
    auto t0 = std::chrono::steady_clock::now();

    // 2) Недоразвитие: второй алгоритм вызывает первого — план на развитие.
    if (in_development(board, board.sideToMove())) {
        Plan p = build_plan(board, movetime_ms);
        if (p.valid) {
            g_plan = std::move(p.next);
            std::cout << "info depth 0 score cp 0 time 0\n";
            return {p.first, 0};
        }
    }

    // 3) Полноценная игра: мощный поиск с PST и системой рисков.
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
            std::cout << "id name Slay\n";
            std::cout << "id level slay\n";
            std::cout << "id author makskok68\n";
            std::cout << "option name Personality type string default auto"
                      << " var auto var slay var ei\n";
            std::cout << "uciok\n" << std::flush;
        } else if (cmd == "setoption") {
            // setoption name Personality value auto|slay|ei
            for (size_t i = 1; i + 1 < tok.size(); ++i) {
                if (tok[i] == "value") {
                    const std::string& v = tok[i + 1];
                    if (v == "slay")      g_persona = Persona::SLAY;
                    else if (v == "ei")   g_persona = Persona::EI;
                    else                  g_persona = Persona::AUTO;
                    g_decided = (g_persona != Persona::AUTO) ? g_decided : false;
                }
            }
        } else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (cmd == "ucinewgame") {
            clear_caches();
            reset_game_history();
            g_decided = false;  // новая партия — новая судьба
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
            decide_persona(rng);
            RootResult r = (g_active == Persona::SLAY)
                               ? slay_go(board, movetime_ms)
                               : go(board, rng, movetime_ms, max_depth);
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
