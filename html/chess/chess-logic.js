/* ================== Шахматное ядро ==================
   Чистые функции над FEN/квадратами. Не зависят от DOM,
   state, чата и звука — можно импортировать в тесты,
   в see_game.html и другие доски. */

export const PIECE_GLYPH = { p:'♟', n:'♞', b:'♝', r:'♜', q:'♛', k:'♚' };
export const FILES = 'abcdefgh';

/* ================== FEN / квадраты ================== */
export function parseFen(fen) {
  const board = new Array(64).fill(null);
  const parts = fen.split(' ');
  let i = 0;
  for (const ch of parts[0]) {
    if (ch === '/') continue;
    if (ch >= '1' && ch <= '8') i += +ch;
    else { board[i++] = ch; }
  }
  return { board, turn: parts[1] === 'w' ? 'w' : 'b' };
}

export function squareName(i) {
  return FILES[i % 8] + (8 - Math.floor(i / 8));
}

export function squareIndex(name) {
  return (8 - parseInt(name[1], 10)) * 8 + FILES.indexOf(name[0]);
}

export function pieceColor(p) {
  return p === p.toUpperCase() ? 'w' : 'b';
}

/* ================== Атака клетки ================== */
export function isAttacked(board, sq, byColor) {
  const r = Math.floor(sq / 8), f = sq % 8;
  const up = byColor === 'w' ? 1 : -1;
  const pawn = byColor === 'w' ? 'P' : 'p';
  for (const df of [-1, 1]) {
    const rr = r + up, ff = f + df;
    if (rr >= 0 && rr < 8 && ff >= 0 && ff < 8 && board[rr*8+ff] === pawn) return true;
  }
  const knight = byColor === 'w' ? 'N' : 'n';
  for (const [dr, df] of [[-2,-1],[-2,1],[-1,-2],[-1,2],[1,-2],[1,2],[2,-1],[2,1]]) {
    const rr = r+dr, ff = f+df;
    if (rr>=0 && rr<8 && ff>=0 && ff<8 && board[rr*8+ff] === knight) return true;
  }
  const king = byColor === 'w' ? 'K' : 'k';
  for (let dr = -1; dr <= 1; dr++) for (let df = -1; df <= 1; df++) {
    if (!dr && !df) continue;
    const rr = r+dr, ff = f+df;
    if (rr>=0 && rr<8 && ff>=0 && ff<8 && board[rr*8+ff] === king) return true;
  }
  const rook  = byColor === 'w' ? 'R' : 'r';
  const bishop= byColor === 'w' ? 'B' : 'b';
  const queen = byColor === 'w' ? 'Q' : 'q';
  for (const [dr, df] of [[-1,0],[1,0],[0,-1],[0,1]]) {
    let rr = r+dr, ff = f+df;
    while (rr>=0 && rr<8 && ff>=0 && ff<8) {
      const p = board[rr*8+ff];
      if (p) { if (p === rook || p === queen) return true; break; }
      rr += dr; ff += df;
    }
  }
  for (const [dr, df] of [[-1,-1],[-1,1],[1,-1],[1,1]]) {
    let rr = r+dr, ff = f+df;
    while (rr>=0 && rr<8 && ff>=0 && ff<8) {
      const p = board[rr*8+ff];
      if (p) { if (p === bishop || p === queen) return true; break; }
      rr += dr; ff += df;
    }
  }
  return false;
}

export function findKing(board, color) {
  const king = color === 'w' ? 'K' : 'k';
  for (let i = 0; i < 64; i++) if (board[i] === king) return i;
  return -1;
}

export function checkSquare(parsed) {
  const k = findKing(parsed.board, parsed.turn);
  if (k < 0) return -1;
  const opp = parsed.turn === 'w' ? 'b' : 'w';
  return isAttacked(parsed.board, k, opp) ? k : -1;
}
