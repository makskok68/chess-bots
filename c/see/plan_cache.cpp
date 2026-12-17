// See (¿¿¿) — кеш планов: держит до 9 готовых веток между ходами. Каждая
// ветка запоминается с хэшами позиций вдоль своего пути. На новом ходу
// Стратег проверяет применимость: если текущая позиция совпала с узлом
// пути (наши узлы — чётные), живой остаток ветки воскресает; застрявший
// посреди план расклеивается — берётся применимый префикс. Мёртвые планы
// ходов не возвращают, но отдают свои пометки «как не надо» — знание
// переживает свои ходы.
#include <algorithm>

#include "core.hpp"

namespace se {

namespace {

struct CachedPlan {
    std::vector<Move> seq;
    std::vector<int> tags;
    std::vector<std::uint64_t> path;  // path[k] = hash позиции перед seq[k]
    std::vector<Note> notes;
    int score = 0;
    bool white_side = true;  // чей план: проверяется на ходах этой стороны
};

std::vector<CachedPlan> g_plans;
std::vector<Note> g_notes;  // анти-знание умерших планов

constexpr std::size_t PLAN_KEEP  = 9;  // «5-9 планов на всякий случай»
constexpr std::size_t NOTES_KEEP = 32;

// Хэши всех позиций ветки: path[0] — исток, path[k] — после seq[0..k).
std::vector<std::uint64_t> path_hashes(Board b, const Line& line) {
    std::vector<std::uint64_t> h;
    h.push_back(b.hash());
    for (const Move m : line.seq) {
        b.makeMove(m);
        h.push_back(b.hash());
    }
    return h;
}

void remember_notes(const std::vector<Note>& notes) {
    for (const Note& n : notes) g_notes.push_back(n);
    if (g_notes.size() > NOTES_KEEP)
        g_notes.erase(g_notes.begin(),
                      static_cast<long>(g_notes.size() - NOTES_KEEP) +
                          g_notes.begin());
}

}  // namespace

void plan_cache_clear() {
    g_plans.clear();
    g_notes.clear();
}

void plan_cache_save(Board& board, const std::vector<Line>& lines) {
    for (const Line& l : lines) {
        if (l.seq.empty()) continue;
        if (g_plans.size() >= PLAN_KEEP) break;
        CachedPlan p;
        p.seq        = l.seq;
        p.tags       = l.tags;
        p.notes      = l.notes;
        p.score      = l.score;
        p.path       = path_hashes(board, l);
        p.white_side = (board.sideToMove() == Color::WHITE);
        g_plans.push_back(std::move(p));
    }
}

std::vector<Line> plan_cache_probe(Board& board) {
    std::vector<Line> alive;
    const std::uint64_t cur = board.hash();
    const bool white_turn = (board.sideToMove() == Color::WHITE);

    std::vector<CachedPlan> keep;
    for (const CachedPlan& p : g_plans) {
        // Планы чужой стороны пропускаем: их проверка — на их ходу
        // (хэш включает очередь, чужая позиция физически не совпадёт).
        if (p.white_side != white_turn) {
            keep.push_back(p);
            continue;
        }
        // наши позиции — чётные узлы пути (исток, после ответа противника, ...)
        int k = -1;
        for (int i = 0; i < static_cast<int>(p.path.size()); i += 2)
            if (p.path[i] == cur) { k = i; break; }
        if (k == -1) {
            remember_notes(p.notes);  // план мёртв: знание остаётся
            continue;                 // (противник ушёл с пути ветки)
        }
        if (k == static_cast<int>(p.seq.size())) continue;  // план сыгран целиком

        // Расклейка: берём применимый префикс остатка — легальность проверяем
        // на копии (makeMove ассертит на нелегальном ходе, поэтому врукую).
        Line l;
        l.src      = "кеш";
        l.score    = p.score;
        l.notes    = p.notes;
        l.disputed = false;
        Board b = board;
        for (int i = k; i < static_cast<int>(p.seq.size()); ++i) {
            Movelist ml;
            movegen::legalmoves(ml, b);
            bool found = false;
            for (int j = 0; j < ml.size(); ++j)
                if (ml[j] == p.seq[i]) { found = true; break; }
            if (!found) break;  // дальше план не живёт — префикс остаётся
            b.makeMove(p.seq[i]);
            l.seq.push_back(p.seq[i]);
            if (i % 2 == 0) l.tags.push_back(p.tags[i / 2]);
        }
        if (!l.seq.empty()) alive.push_back(std::move(l));
        // воскресший из кеша уходит: пересохранит plan_cache_save на этом ходу
    }

    g_plans = std::move(keep);
    return alive;
}

std::vector<Note> plan_cache_notes() {
    return g_notes;
}

}  // namespace se
