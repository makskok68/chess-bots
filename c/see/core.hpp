// See (¿¿¿) — общее ядро: константы, кеши, Eval-модуль, поиск.
// Личности-модули: development.cpp (Развитие + его саб-оценщик),
// pve.cpp (Стратег/PvE — Построитель), pvp.cpp (Стратег/PvP — Проверятель),
// audit.cpp (Саб-оценщик PvP), risk.cpp (Risk — арбитраж готовых веток).
#pragma once

#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "chess.hpp"  // https://github.com/Disservin/chess-library

using namespace chess;

namespace se {

constexpr int LIMIT         = 4096;
constexpr int RISK_CAP       = LIMIT / 4;  // абсолютный потолок риска: 1024
constexpr int DEPTH         = 7;
constexpr int BRANCH        = 7;
constexpr int UNPRED_WEIGHT = 15;
constexpr int INF           = 1'000'000'000;
constexpr int MATE_SCORE    = 90'000;
constexpr int POOL_WINDOW   = 20;
constexpr int ALPHA_MARGIN  = 21;
constexpr int RISK_PENALTY  = 4;  // score -= raw_risk / RISK_PENALTY

// Стратег: PvE строит ветки, PvP доводит их поиском.
constexpr int PVE_DEPTH       = 4;   // Построитель: 4 ply от корня
constexpr int PVP_EXTRA_PLIES = 3;   // Проверятель: +3 ply (итого 7 = DEPTH)
constexpr int PVP_FINAL       = 3;   // Проверятель доводит лучшие 3
constexpr int PVP_EVAL_W      = 150; // повышенный eval: вес x1.5 на этапе PvP
constexpr int PVP_CHECK_W     = 2;   // шах в стратегии PvP весит вдвое

// Саб-оценщик PvP: штрафы за вердикты, юзабельность ветки.
constexpr int AUDIT_DISASTER = 500;  // фигура висит без единого защитника
constexpr int AUDIT_BAD      = 150;  // размен вниз
constexpr int AUDIT_REINF    = 30;   // ценных фигур с дефицитом защиты
constexpr int USABLE_MIN     = -200; // позиция после хода+ответа хуже — ветка дурит

// Risk: арбитраж готовых веток через Eval-модуль.
constexpr int ARGUE_MARGIN = 60;  // Risk перебивает Стратега при перевесе на столько
constexpr int HANG_W       = 2;   // штраф за висящие фигуры после хода: value / HANG_W

// Развитие.
constexpr int OPENING_MAX_MOVE = 12;  // после этого хода развитие — не его работа
constexpr int DEV_MIN_BRANCH   = 2;   // меньше кандидатов — пасует Стратегу
constexpr int DEV_CASTLE_BONUS = 40;
constexpr int DEV_PROGRESS_W   = 60;  // награда за каждую снятую единицу недоразвития
constexpr int DEV_ASK_FLOOR    = -80; // саб-оценщик развития: PvP ответил хуже — штраф

inline Color opposite(Color c) { return c == Color::WHITE ? Color::BLACK : Color::WHITE; }

// ---- типы ----
struct Verdict {
    int disasters = 0;
    int bads = 0;
    int reinforcements = 0;
};

struct Branch {
    Move m;
    int risk;    // сырой риск score_risk
    int score;   // рейтинг ветки на текущем этапе
};

struct RootResult {
    std::string uci;
    int best_score;
};

// ---- кеши (чистятся на каждом go / ucinewgame) ----
void clear_caches();

// ---- ядро и Eval-модуль ----
int piece_importance(PieceType pt);
int piece_value(PieceType pt);
bool is_center(Square sq);
int pst_bonus(PieceType pt, Square sq);
int eval_material(const Board& board);
int eval_module(Board& board, Color perspective);  // Eval-модуль: им спорит Risk
Bitboard get_attackers(const Board& board, Color color, Square sq);
int unpredictability_raw(Board& board);
int score_risk(Board& board, Move move);
int strategy_bonus(Board& board, Move m, int check_w);
int mvv_lva(Board& board, Move m);
std::vector<Move> ordered_top(Board& board, const Movelist& ml, int n);
int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta);
bool is_checkmate_after(Board& board);
int move_strength(Board& board, Move m, Color perspective, int depth);
RootResult pick_one(Board& board, std::mt19937& rng, int depth);
int undeveloped_units(const Board& board, Color us);
bool in_development(const Board& board, Color us);
bool is_developing(Board& board, Move m, Color us);

// ---- Саб-оценщик PvP (audit.cpp) ----
Verdict audit_position(const Board& board, Color us);
int audit_penalty(const Verdict& v);
int pvp_ask(Board& board, Color us, int depth);              // «насколько хороша позиция»
bool pvp_usable(Board& board, Move m, Color us);             // ветка не дурит?

// ---- Стратег/PvE — Построитель (pve.cpp) ----
bool pve_build(Board& board, std::vector<Branch>& branches);

// ---- Стратег/PvP — Проверятель (pvp.cpp) ----
void pvp_deepen(Board& board, std::vector<Branch>& branches, long long movetime_ms,
                const std::function<long long()>& elapsed_ms);

// ---- Risk — арбитраж готовых веток (risk.cpp) ----
bool risk_arbitrate(Board& board, std::vector<Branch>& branches, std::mt19937& rng,
                    RootResult& out);

// ---- Развитие + его саб-оценщик (development.cpp) ----
bool dev_build(Board& board, std::vector<Branch>& branches);

}  // namespace se
