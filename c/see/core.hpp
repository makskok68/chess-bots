// See (¿¿¿) — общее ядро: константы, метки веток, кеши, Eval-модуль, поиск.
//
// Конвейер независимого мышления (по образцу разъединения BS):
//   pve.cpp         — PvE строит ветку (линия с метками ходов);
//   audit.cpp       — Саб PvE + Саб PvP: вердикты, pvp_ask;
//   pvp.cpp         — PvP достраивает ветку стратегией атаки;
//   strategy.cpp    — Strategy: приёмка всей готовой ветки (развитие+битва);
//   risk.cpp        — Risk: рискованные места, возврат стратегу с пометками;
//   eval.cpp        — Eval+Sub Eval: суд спора, частичная перегенерация;
//   main.cpp        — роутер с бюджетом 5 секунд на всё.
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

// В этой версии Disservin/chess-library противоположный цвет — operator~.
inline Color opposite(Color c) noexcept { return ~c; }

constexpr int LIMIT         = 4096;
constexpr int RISK_CAP       = LIMIT / 4;  // абсолютный потолок риска: 1024
constexpr int DEPTH         = 7;
constexpr int BRANCH        = 7;
constexpr int UNPRED_WEIGHT = 15;
constexpr int INF           = 1'000'000'000;
constexpr int MATE_SCORE    = 90'000;
constexpr int POOL_WINDOW   = 20;
constexpr int ALPHA_MARGIN  = 21;
constexpr int RISK_PENALTY  = 4;

// Зелёные моменты: Strategy/Risk отмечают особо удачные ходы принятых
// веток. Кеш переживает ими смерть плана: следующий план растёт из
// признанного хорошего, а не строится с нуля.
constexpr int GREEN_MAX      = 2;   // меток на ветку — не свалка
constexpr int GREEN_KEEP     = 8;   // пул переживших ходы зелёных моментов
constexpr int GREEN_SEEDS    = 2;   // зелёных каркасов за ход — не больше
constexpr int STRAT_GREEN    = 100; // приёмка с этой цены — зелёная метка
constexpr int RISK_GREEN     = 150; // риск ниже — зелёная метка от Risk

// Бюджет конвейера: 5 секунд на все про все.
constexpr long long BUDGET_MS   = 5000;
constexpr int PVE_BUDGET_PCT    = 32;  // PvE + его саб-оценщик и доработка
constexpr int PVP_BUDGET_PCT    = 27;  // PvP + его саб-оценщик и доработка
constexpr int STRAT_BUDGET_PCT  = 13;  // Strategy + Саб Strategy
constexpr int RISK_BUDGET_PCT   = 10;  // Risk + Саб Risk
constexpr int MULTI_BUDGET_PCT   = 7;   // Multi + его Саб; остаток — спор и Eval

// Эстафета PvE→PvP: общий бюджет ветки делит Стратег — директивой по
// дефициту развития. PvE кладёт фундамент нечётной длины (кончается НАШИМ
// ходом — угроза на столе), PvP достраивает битвой остаток (ответ против-
// ника на угрозу + волны). Развитие думает только PvE, поэтому фундамент
// всегда его; когда фигуры развиты — Стратег отдаёт бюджет бою.
constexpr int LINE_TOTAL_PLIES = 10; // бюджет ветки на все про все
constexpr int PVE_PLIES_MIN    = 3;  // фундамент: минимум развития
constexpr int PVE_PLIES_MAX    = 7;  // фундамент: максимум, пока бой не забрал
constexpr int PVE_REPLY_D      = 2;   // глубина выбора ответа противника
constexpr int DEV_MIN_BRANCH   = 2;   // меньше кандидатов — PvE пасует фолбэку

// Директива Стратега: сколько ply фундамента (PvE) и сколько боя (PvP).
struct Directive {
    int pve;
    int pvp;
};
Directive strategy_directive(const Board& board, Color us);
constexpr int PVP_FINAL      = 5;   // PvP обрабатывает первые 5 веток
constexpr int PVP_EVAL_W     = 150; // повышенный eval: вес x1.5
constexpr int PVP_CHECK_W    = 2;   // шах в стратегии PvP весит вдвое

// Саб-оценщики: штрафы за вердикты и полы неудовлетворительности.
constexpr int AUDIT_DISASTER = 500;  // фигура висит без единого защитника
constexpr int AUDIT_BAD      = 150;  // размен вниз
constexpr int AUDIT_REINF    = 30;   // ценных фигур с дефицитом защиты
constexpr int AUDIT_DEV      = 40;   // конь/слон всё ещё на исходной клетке
constexpr int AUDIT_PAWN     = 35;   // сдвоенная или изолированная пешка
constexpr int AUDIT_KING     = 30;   // король всё ещё на исходной клетке (не рокировался)
constexpr int USABLE_MIN     = -200; // PvP-саб: после лучшего ответа хуже — дурит
constexpr int PVP_TAKEOVER   = 0;    // ниже — PvP сам не рад драться: фолбэку
constexpr int MULTI_LINES    = 3;    // веток Multi за ход — взгляд, не паноптикум
constexpr int DEV_ASK_FLOOR  = -80;  // Саб PvE: PvP ответил хуже — «слабо»
constexpr int STRAT_MIN      = -100; // Саб Strategy: приёмка ниже — на доработку
constexpr int EVAL_MIN       = 0;    // Sub Eval: судья ниже — ветка не принимается

// Risk: точечные минусы за риск и порог «прямо очень плохо».
constexpr int RISK_HARD      = 500;  // суммарный риск ветки — возврат стратегу
constexpr int KING_RISK_CAP  = 500;  // король под огнём после нашего хода — кандидат мимо
constexpr int MATE_THREAT    = 800;  // противник матует в конце ветки
constexpr int RISK_NOTE_MIN  = 100;  // с этой цены ход получает точечную пометку

// Развитие (часть PvE).
constexpr int OPENING_MAX_MOVE = 12;
constexpr int DEV_CASTLE_BONUS = 40;
constexpr int DEV_PROGRESS_W   = 60;

// Метки частей ветки — по ним Eval перегенерирует частично.
enum SegTag : int { SEG_DEV = 0, SEG_ATTACK = 1 };

// Пометка «как не надо»: чья часть, какой ход, что не так.
struct Note {
    int domain;        // SEG_DEV / SEG_ATTACK
    Move bad;          // ход-виновник (может быть невалидным для текстовых пометок)
    std::string text;
};

// Зелёный момент: ход + его домен (каким сегментом он был в родной ветке).
struct GreenSpot {
    Move move;
    int domain;        // SEG_DEV / SEG_ATTACK
};

// Ветка: seq = [наш, ответ, наш, ответ, ...], наши ходы на чётных индексах;
// tags — метки наших ходов слева направо; ply_risk — точечный риск каждого
// нашего хода (заполняет Risk, индексы как у seq).
struct Line {
    std::vector<Move> seq;
    std::vector<int> tags;
    std::vector<int> ply_risk;
    int score = 0;
    std::vector<Note> notes;
    bool disputed = false;   // Risk вернул, Стратег не согласен — суд у Eval
    const char* src = "PvE"; // кто положил первый ход ветки (авторство)
    std::vector<GreenSpot> green;  // зелёные моменты: что тут признано хорошим
};

struct RootResult {
    std::string uci;
    int best_score;
};

// ---- поиск (search.cpp) ----
constexpr int QSEARCH_MAX = 6;  // глубина досчёта взятий на листьях (quiescence)
int alpha_beta(Board& board, Color perspective, int depth, int alpha, int beta);
int qsearch(Board& board, Color perspective, int alpha, int beta, int qdepth);
int move_strength(Board& board, Move m, Color perspective, int depth);
RootResult multi_last_breath(Board& board);
int strategy_bonus(Board& board, Move m, int check_w);

// ---- роутер (router.cpp) ----
RootResult go(Board& board, std::mt19937& rng, long long movetime_ms, int max_depth,
              const std::string& base_fen, const std::vector<std::string>& history);

// ---- кеш планов (plan_cache.cpp) ----
// Держит 5-9 готовых веток между ходами. На новом ходу Стратег проверяет,
// что из них применимо к текущей позиции (по хэшам пути ветки); живой
// остаток воскресает, мёртвые планы расклеиваются на пометки «как не надо».
void plan_cache_clear();
void plan_cache_save(Board& board, const std::vector<Line>& lines);
std::vector<Line> plan_cache_probe(Board& board);  // воскресшие префиксы
std::vector<Note> plan_cache_notes();              // анти-знание умерших

// ---- кеши (чистятся на каждом go / ucinewgame) ----
void clear_caches();

// ---- ядро и Eval-модуль ----
int piece_importance(PieceType pt);
int piece_value(PieceType pt);
bool is_center(Square sq);
int pst_bonus(PieceType pt, Square sq);
int eval_material(const Board& board);
int eval_module(Board& board, Color perspective);
Bitboard get_attackers(const Board& board, Color color, Square sq);
int unpredictability_raw(Board& board);
int score_risk(Board& board, Move move);
int strategy_bonus(Board& board, Move m, int check_w);
int mvv_lva(Board& board, Move m);
std::vector<Move> ordered_top(Board& board, const Movelist& ml, int n);
bool is_checkmate_after(Board& board);
int undeveloped_units(const Board& board, Color us);
bool in_development(const Board& board, Color us);
bool is_developing(Board& board, Move m, Color us);

// ---- сервисы ядра для конвейера ----
Move best_reply(Board& board, Color perspective);   // лучший ход стороны хода против perspective
Move best_attack(Board& board, Color us);           // лучший взятие/шах
Move best_quiet_threat(Board& board, Color us);     // тихая угроза: не взятие/шах,
                                                    // но давление на чужой двор растёт
bool is_forbidden(const std::vector<Note>& anti, int domain, Move m);
void green_push(Line& line, Move m, int domain);  // отметить зелёный момент
void line_replay(Board& board, const Line& line, int plies);    // применить первые plies ходов
int line_final_eval(Board& board, const Line& line, Color us);  // eval конца линии

constexpr int PSYCH_MIN_PLIES = 8;    // минимум выборки (ply абонента)
constexpr int PSYCH_MAX_PLIES = 100;  // окно наблюдения (ply абонента)
constexpr int PSYCH_MIN_OPP   = 3;    // минимум случаев «у него был выбор»
constexpr int PSYCH_READY_PCT = 70;   // приговор: прикол подтверждён
constexpr int PSYCH_ANTI_PCT  = 30;   // приговор: категорию избегает
constexpr int PSYCH_CAP_W     = 250;  // максимум тяги к взятиям
constexpr int PSYCH_CHECK_W   = 150;  // максимум тяги к шахам
constexpr int PSYCH_ADV_W     = 100;  // максимум храбрости (лезет под бой)
constexpr int PSYCH_PAWN_W    = 100;  // максимум опеки над пешками
constexpr int PSYCH_ROCK_W    = 100;  // максимум привязанности к рокировке
constexpr int PSYCH_QUIET_W   = 120;  // максимум тяги к тихим ходам

// ---- Psychopath (psychopath.cpp) ----
// Наблюдатель абонента: до PSYCH_MAX_PLIES ply его ходы сравниваются с
// ожиданием See (best_reply в той же позиции при реплее истории) и с его
// же прошлым поведением. Копятся числа: Точность (доля ожидаемых ходов),
// Шум (остальное) и «приколы» — правила поведения. Положительный прикол:
// категория выбирается в >= PSYCH_READY_PCT случаев («берёт то, что
// бьётся», «шахует при возможности», «лезет под бой», «берёт проигрышные
// взятия», «опека: пешечный ход не бросает пешку», «рокирует, пока
// легально»). Анти-прикол: категория избегается (<= PSYCH_ANTI_PCT случаев)
// — «никогда не шахует», «не забирает висяки», «не жертвует» — тоже модель.
// Отдельно
// страх: когда у абонента что-то висит (standing_risk), снижает ли он
// угрозу своим ходом — «на какие ходы он побоится ответить». Приговор:
// любой подтверждённый прикол или анти-прикол при выборке >= PSYCH_MIN_OPP
// — модель готова, и ответы противника внутри веток идут через
// psych_reply: сила хода плюс тяга к любимым категориям и отвращение к
// избегаемым.
struct PsychProfile {
    int seen = 0;        // ply абонента с наблюдением
    int hits = 0;        // совпали с ожиданием See
    int caps = 0;        // факты: взятия абонента
    int checks = 0;      // факты: шахи абонента
    int quiet = 0;       // факты: тихие ходы
    int cap_opp = 0;     // прикол «берёт»: взятие было доступно / взял
    int cap_hit = 0;
    int chk_opp = 0;     // прикол «шахует»: шах был доступен / шаханул
    int chk_hit = 0;
    int adv_opp = 0;     // прикол «храбрец»: можно было лезть под бой / полез
    int adv_hit = 0;
    int soft_opp = 0;    // прикол «жадина»: было проигрывающее взятие / взял
    int soft_hit = 0;
    int pawn_opp = 0;    // прикол «опека»: пешечный ход / пешка осталась под защитой
    int pawn_hit = 0;
    int rock_opp = 0;    // прикол «рокировка»: рокировка была легальна / рокируюсь
    int rock_hit = 0;
    int sacr_opp = 0;    // прикол «жертва»: жертва была возможна / пожертвовал
    int sacr_hit = 0;
    int fear_opp = 0;    // страх: у него висело / снизил угрозу своим ходом
    int fear_res = 0;
    int accuracy_pct() const { return seen ? hits * 100 / seen : 0; }
    int quiet_pct()   const { return seen ? quiet * 100 / seen : 0; }
    int noise_pct()   const { return 100 - accuracy_pct(); }
    static bool rule_yes(int opp, int hit) {
        return opp >= PSYCH_MIN_OPP && hit * 100 / opp >= PSYCH_READY_PCT;
    }
    static bool rule_no(int opp, int hit) {
        return opp >= PSYCH_MIN_OPP && hit * 100 / opp <= PSYCH_ANTI_PCT;
    }
    bool ready() const {
        return seen >= PSYCH_MIN_PLIES &&
               (rule_yes(cap_opp, cap_hit) || rule_yes(chk_opp, chk_hit) ||
                rule_yes(adv_opp, adv_hit) || rule_no(cap_opp, cap_hit) ||
                rule_no(chk_opp, chk_hit)  || rule_no(adv_opp, adv_hit) ||
                rule_yes(pawn_opp, pawn_hit) || rule_no(sacr_opp, sacr_hit) ||
                (rock_opp > 0 && rock_hit > 0) ||  // рокировка — одна попытка
                (seen >= PSYCH_MIN_PLIES && quiet_pct() >= PSYCH_READY_PCT));
    }
};

void psych_observe(const std::string& base_fen, const std::vector<std::string>& history,
                   Color us, long long deadline_ms,
                   const std::function<long long()>& elapsed_ms);
const PsychProfile& psych_profile();
Move psych_reply(Board& board, Color perspective);  // ответ абонента по модели
void psych_cache_init(const std::string& argv0);    // путь кеша: рядом с бинарником
void psych_cache_clear();                           // ucinewgame: профиль сгорает

// ---- Саб-оценщики (audit.cpp) ----
struct Verdict {
    int disasters = 0; int bads = 0; int reinforcements = 0;  // тактика
    int dev_gaps = 0;   // лёгкие на исходных клетках
    int pawn_gaps = 0;  // сдвоенные/изолированные пешки
    int king_home = 0;  // король на исходной клетке
};
Verdict audit_position(const Board& board, Color us);
int standing_risk(const Board& board, Color us);  // риск позиции в сотых (математика Risk)
int king_risk(const Board& board, Color us);      // опасность короля: зона, щит, открытые линии
int audit_penalty(const Verdict& v);        // тактический штраф — конвейер (PvE/PvP)
int audit_penalty_full(const Verdict& v);   // полный штраф: тактика + развитие + структура — приёмка Стратега
int pvp_ask(Board& board, Color us, int depth);              // «насколько хороша позиция»
bool pvp_take_all(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
                  const Directive& dir, long long deadline_ms,
                  const std::function<long long()>& elapsed_ms);  // PvE пасует — PvP забирает все ply
bool multi_review(Board& board, std::vector<Line>& lines, std::mt19937& rng,
                  long long deadline_ms, const std::function<long long()>& elapsed_ms);

// ---- Конвейер ----
// pve.cpp — PvE строит ветки; Саб PvE внутри: слабо — переделывает сам.
bool pve_build(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
               const Directive& dir,
               long long deadline_ms, const std::function<long long()>& elapsed_ms);
// pvp.cpp — PvP достраивает атакой; Саб PvP внутри: дурит — переделывает атаку.
void pvp_extend(Board& board, std::vector<Line>& lines, const std::vector<Note>& anti,
                const Directive& dir,
                long long deadline_ms, const std::function<long long()>& elapsed_ms);
// Частичная перегенерация (по меткам), зовут Strategy/Risk/Eval.
bool pve_rework_dev(Board& board, Line& line, const std::vector<Note>& anti, const char* tag);
bool pvp_rework_attack(Board& board, Line& line, const std::vector<Note>& anti, const char* tag);
// Достроить короткую ветку до PvE-длины (для воскресших планов кеша).
void pve_complete(Board& board, Line& line, const std::vector<Note>& anti,
                  const Directive& dir);
// strategy.cpp — Strategy: приёмка готовой ветки целиком; Саб Strategy
// возвращает конкретные моменты на доработку (развитие или битва).
void strategy_review(Board& board, std::vector<Line>& lines,
                     long long deadline_ms, const std::function<long long()>& elapsed_ms);
// risk.cpp — Risk: рискованные места; Саб Risk возвращает стратегу с
// пометками; несогласие → line.disputed.
void risk_review(Board& board, std::vector<Line>& lines, std::mt19937& rng,
                 long long deadline_ms, const std::function<long long()>& elapsed_ms);
// eval.cpp — Eval + Sub Eval: суд спора. Принимает или перегенерирует частично.
bool eval_judge(Board& board, Line& line, std::mt19937& rng,
                long long deadline_ms, const std::function<long long()>& elapsed_ms);

}  // namespace se