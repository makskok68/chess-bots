// See (¿¿¿) — Risk: оценивает уже готовые ветки Стратега. Риски — что
// висит после хода; выгода — через Eval-модуль (разница «после/до»).
// Может спорить со Стратегом: если его лучший переводится Risk'ом хуже
// на ARGUE_MARGIN, перебивает его своим вердиктом.
#include <algorithm>

#include "core.hpp"

namespace se {

namespace {

// Сырой риск готовой ветки: что останется висеть у нас после хода + шах нам.
int hang_risk(Board& board, Move m, Color us) {
    Color them = opposite(us);
    int risk = 0;
    board.makeMove(m);
    if (board.inCheck() && board.sideToMove() == us) risk += 60;
    for (int i = 0; i < 64; ++i) {
        Square sq(i);
        Piece p = board.at(sq);
        if (p.type() == PieceType::NONE || p.color() != us) continue;
        if (p.type() == PieceType::KING) continue;
        Bitboard att = get_attackers(board, them, sq);
        if (!att) continue;
        Bitboard def = get_attackers(board, us, sq);
        if (def.count() == 0) risk += piece_value(p.type()) / 2;
    }
    board.unmakeMove(m);
    return risk;
}

}  // namespace

bool risk_arbitrate(Board& board, std::vector<Branch>& branches, std::mt19937& rng,
                    RootResult& out) {
    if (branches.empty()) return false;
    Color us = board.sideToMove();
    const int before = eval_module(board, us);

    struct Final { Branch b; int benefit; int final; };
    std::vector<Final> judged;
    judged.reserve(branches.size());
    for (const auto& br : branches) {
        board.makeMove(br.m);
        int benefit = eval_module(board, us) - before;
        board.unmakeMove(br.m);
        int hang = hang_risk(board, br.m, us);
        if (hang > RISK_CAP) continue;  // Risk кладёт veto на самоубийственные ветки
        judged.push_back({br, benefit,
                          br.score + benefit / 2 - hang / HANG_W});
    }
    if (judged.empty()) return false;

    int best_final = -INF;
    for (const auto& j : judged) best_final = std::max(best_final, j.final);

    // Вердикт Risk'а: лучший по итоговой оценке.
    const Final* risk_top = &judged[0];
    for (const auto& j : judged)
        if (j.final > risk_top->final) risk_top = &j;

    // Спор со Стратегом: его фаворит — ветки[0]. Если вердикт Risk'а
    // совпал или Стратег ведёт в пределах ARGUE_MARGIN — Стратег прав,
    // иначе Risk перебивает его через Eval-модуль.
    const Branch& strategist_top = branches[0];
    int strategist_final = risk_top->final;
    for (const auto& j : judged)
        if (j.b.m == strategist_top.m) { strategist_final = j.final; break; }

    Move chosen;
    if (risk_top->b.m != strategist_top.m &&
        risk_top->final >= strategist_final + ARGUE_MARGIN) {
        chosen = risk_top->b.m;  // Risk выиграл спор
    } else {
        // Непредсказуемость ¿¿¿: пул лучших в окне POOL_WINDOW, сортировка
        // по риску, случайный выбор из верхней половины.
        std::vector<const Final*> top;
        for (const auto& j : judged)
            if (j.final >= best_final - POOL_WINDOW) top.push_back(&j);
        std::stable_sort(top.begin(), top.end(),
                         [](const Final* a, const Final* b) { return a->b.risk < b->b.risk; });
        int pool = std::max(1, static_cast<int>(top.size()) / 2);
        std::uniform_int_distribution<int> dist(0, pool - 1);
        chosen = top[dist(rng)]->b.m;
    }

    int score = 0;
    for (const auto& j : judged)
        if (j.b.m == chosen) { score = j.final; break; }
    out = {uci::moveToUci(chosen), score};
    return true;
}

}  // namespace se
