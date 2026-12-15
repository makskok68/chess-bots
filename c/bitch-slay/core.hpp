// Bitch Slay — общее ядро: константы, типы, кеши, оценка, риски, поиск.
// Личности-модули: pve.cpp (Построитель), pvp.cpp (Проверятель),
// pvb.cpp (Избиратель-роутер), paranoid.cpp (Параноик + пул планов).
#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "chess.hpp"  // https://github.com/Disservin/chess-library

using namespace chess;

namespace bs {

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

// Параноик и пул планов (Bitch Slay)
constexpr int PLAN_POOL       = 5;   // роутер держит до 5 живых веток
constexpr int PARANOID_TOYS   = 3;   // максимум приколов Параноика на пересборку
constexpr int PARANOID_WEAK   = 150; // audit_penalty в узле >= столько — слабое место
constexpr int PARANOID_DROP   = 60;  // прикол хуже оригинала на узле >= — не дури
constexpr int PARANOID_AUDIT  = 300; // суммарный аудит линии-прикола — потолок
constexpr int PREP_REPLIES    = 2;   // подготовленных ответов противника на узел

// Глубины экспертов (Bitch Slay): PvE — как было, PvP — глубже и eval-тяжелее
constexpr int PVE_DEPTH       = 4;   // Построитель: 4 ply от корня, линия кончается ходом противника
constexpr int PVP_EXTRA_PLIES = 6;   // Проверятель: +6 ply (итого 10 — снова чёт)
constexpr int PVP_EVAL_W      = 150; // eval в счёте Проверятеля весит x1.5 (риск-штраф без изменений)


inline Color opposite(Color c) { return c == Color::WHITE ? Color::BLACK : Color::WHITE; }

// ---- типы ----
struct Verdict {
    int disasters = 0;
    int bads = 0;
    int reinforcements = 0;
};

struct PlanLine {
    int score = 0;  // рейтинг ветки: роутер слушает самую высокую
    std::unordered_map<std::uint64_t, std::string> next;
};

struct PoolResult {
    std::vector<PlanLine> lines;
    std::string first;  // ход, которым роутер отвечает сейчас
};

struct Branch {
    Move m;
    int risk;
    int score;
};

struct RootResult {
    std::string uci;
    int best_score;
};

// ---- кеши (чистятся на каждом go / ucinewgame) ----
extern std::unordered_map<std::uint64_t, int> g_seen;  // история позиций партии
extern std::vector<PlanLine> g_pool;                   // пул живых веток

void clear_caches();
void reset_game_history();

// ---- ядро ----
int piece_importance(PieceType pt);
int piece_value(PieceType pt);
bool is_center(Square sq);
int pst_bonus(PieceType pt, Square sq, bool is_white);
int eval_material(const Board& board);
Bitboard get_attackers(const Board& board, Color color, Square sq);
Verdict audit_position(const Board& board, Color us);
int audit_penalty(const Verdict& v);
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

// ---- личности ----
bool pve_build(Board& board, std::unordered_map<std::uint64_t, int>& path,
               std::vector<Branch>& branches);
void pvp_deepen(Board& board, std::unordered_map<std::uint64_t, int>& path,
                std::vector<Branch>& branches, long long movetime_ms,
                const std::function<long long()>& elapsed_ms);
bool pvb_verify(Board& board, Move chosen, long long movetime_ms,
                const std::function<long long()>& elapsed_ms);
PoolResult build_pool(Board& board, long long movetime_ms);

}  // namespace bs
