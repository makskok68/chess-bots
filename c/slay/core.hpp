// Slay — общее ядро: константы, типы, кеши, оценка, риски, поиск.
// Личности-модули: pve.cpp (Построитель), pvp.cpp (Проверятель),
// pvb.cpp (Избиратель + сборка плана), slay.cpp (базовая Slay-охота + раздвоение).
#pragma once

#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "chess.hpp"  // https://github.com/Disservin/chess-library

using namespace chess;

namespace slay {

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
constexpr int PVE_DEPTH        = 4;   // Построитель: 4 ply от корня, линия кончается ходом противника
constexpr int PLAN_PLIES       = 8;   // длина плановой линии (наши ходы)
constexpr int PLAN_TOLERANCE   = 120; // Избиратель: план хуже лучшего на >= столько cp — в мусор
constexpr int OPENING_MAX_MOVE = 12;  // после этого хода развитие — не его работа

constexpr int REP_PENALTY = 150;  // штраф за ход к виденной позиции
constexpr int REP_HARD    = 3;    // >= повторов — ход ведёт партию по кругу

// Саб-оценщики: штрафы за вердикты по ветке
constexpr int AUDIT_DISASTER  = 500;  // фигура висит без единого защитника
constexpr int AUDIT_BAD       = 150;  // атакующий дешевле атакуемой (размен вниз)
constexpr int AUDIT_REINF     = 30;   // ценных фигур с дефицитом защиты
constexpr int USABLE_MIN      = -200; // начальная позиция хуже — план неюзабелен

inline Color opposite(Color c) { return c == Color::WHITE ? Color::BLACK : Color::WHITE; }

// ---- типы ----
struct Branch {
    Move m;
    int risk;
    int score;
};

struct RootResult {
    std::string uci;
    int best_score;
};

struct Verdict {
    int disasters = 0;
    int bads = 0;
    int reinforcements = 0;
};

struct Plan {
    bool valid = false;
    std::string first;
    std::unordered_map<std::uint64_t, std::string> next;
};

// ---- кеши (чистятся на каждом go / ucinewgame) ----
extern std::unordered_map<std::uint64_t, int> g_seen;   // история позиций партии
extern std::unordered_map<std::uint64_t, std::string> g_plan;  // кеш плана

void clear_caches();
void reset_game_history();

// ---- ядро ----
int piece_importance(PieceType pt);
int piece_value(PieceType pt);
bool is_center(Square sq);
int pst_bonus(PieceType pt, Square sq, bool is_white);
int eval_material(const Board& board);
Bitboard get_attackers(const Board& board, Color color, Square sq);
int unpredictability_raw(Board& board);
int score_risk(Board& board, Move move);
int strategy_bonus(Board& board, Move m);
std::vector<Move> ordered_top(Board& board, const Movelist& ml, int n);
int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta,
               std::unordered_map<std::uint64_t, int>& path);
bool is_checkmate_after(Board& board);
int move_strength(Board& board, Move m, Color perspective, int depth,
                  std::unordered_map<std::uint64_t, int>& path);
RootResult pick_one(Board& board, std::mt19937& rng, int depth);
int undeveloped_units(const Board& board, Color us);
bool in_development(const Board& board, Color us);
bool is_developing(Board& board, Move m, Color us);

// ---- саб-оценщики ----
Verdict audit_position(const Board& board, Color us);
int audit_penalty(const Verdict& v);

// ---- личности ----
bool pve_build(Board& board, std::unordered_map<std::uint64_t, int>& path,
               std::vector<Branch>& branches);
void pvp_deepen(Board& board, std::unordered_map<std::uint64_t, int>& path,
                std::vector<Branch>& branches, long long movetime_ms,
                const std::function<long long()>& elapsed_ms);
bool pvb_verify(Board& board, Move chosen, long long movetime_ms,
                const std::function<long long()>& elapsed_ms);
Plan build_plan(Board& board, long long movetime_ms);

// ---- раздвоение личности и базовая Slay (slay.cpp) ----
enum class Persona { AUTO, SLAY, EI };
extern Persona g_persona;
extern Persona g_active;
extern bool    g_decided;
void decide_persona(std::mt19937& rng);
RootResult slay_go(Board& board, long long movetime_ms);

RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth);

}  // namespace slay
