// tracks the game from what the reader sees, asks stockfish, and grades moves.
#include "include/puzzlesolvi.h"
#include "vision.h"
#include "stockfish/bitboard.h"
#include "stockfish/endgame.h"
#include "stockfish/movegen.h"
#include "stockfish/position.h"
#include "stockfish/search.h"
#include "stockfish/thread.h"
#include "stockfish/tt.h"
#include "stockfish/uci.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>

namespace PSQT { void init(); }

namespace {
struct Null : std::streambuf { int overflow(int c) override { return c; } } nullbuf;
struct Line { std::string uci, san, grade; int cp = 0, mate = 0; double win = 0; };
struct Analysis { std::vector<Line> lines; int depth = 0; };
struct Played { std::string from, uci, san; int capSq = -1; };

vision::Reader reader;
bool ready = false, whiteBottom = true, tracked = false;
std::string fen, pending;          // current position, and a placement seen once
int pendingCount = 0;
Played last;
std::map<std::string, Analysis> cache;

double winChance(int cp) { return 100 / (1 + std::exp(-0.00368 * cp)); }
std::string field(const std::string &f, int n) { std::istringstream s(f); std::string t; while (n-- >= 0) s >> t; return t; }

struct Pos {                       // a position with its own state stack
  std::deque<StateInfo> st; Position p;
  explicit Pos(const std::string &f) { st.emplace_back(); p.set(f, false, &st.back(), Threads.main()); }
  void push(Move m) { st.emplace_back(); p.do_move(m, st.back()); }
};

bool legalFen(const std::string &f) {
  std::string b = field(f, 0); int k = 0, K = 0;
  for (char c : b) { k += c == 'k'; K += c == 'K'; if (c == '?') return false; }
  if (k != 1 || K != 1) return false;
  std::string first = b.substr(0, b.find('/')), end = b.substr(b.rfind('/') + 1);
  if ((first + end).find_first_of("pP") != std::string::npos) return false;
  for (char c : {'p', 'P'}) if (std::count(b.begin(), b.end(), c) > 8) return false;
  int n = 0; for (char c : b) n += isalpha(c) != 0;
  if (n > 32) return false;
  Pos q(f); Color us = q.p.side_to_move();
  return !(q.p.attackers_to(q.p.square<KING>(~us)) & q.p.pieces(us));
}

std::string san(const std::string &f, Move m) {
  Pos q(f); Position &p = q.p; std::string s;
  Square a = from_sq(m), b = to_sq(m); PieceType pt = type_of(p.piece_on(a));
  if (type_of(m) == CASTLING) s = b > a ? "O-O" : "O-O-O";
  else {
    if (pt == PAWN) { if (p.capture(m)) s += char('a' + file_of(a)); }
    else {
      s += " PNBRQK"[pt];
      bool other = false, sameF = false, sameR = false;
      for (const auto &e : MoveList<LEGAL>(p)) {
        Move o = e; if (o == m || to_sq(o) != b || type_of(o) == CASTLING || type_of(p.piece_on(from_sq(o))) != pt) continue;
        other = true; sameF |= file_of(from_sq(o)) == file_of(a); sameR |= rank_of(from_sq(o)) == rank_of(a);
      }
      if (other) { if (!sameF || sameR) s += char('a' + file_of(a)); if (sameF) s += char('1' + rank_of(a)); }
    }
    if (p.capture(m)) s += 'x';
    s += UCI::square(b);
    if (type_of(m) == PROMOTION) { s += '='; s += " PNBRQK"[promotion_type(m)]; }
  }
  q.push(m);
  if (p.checkers()) s += MoveList<LEGAL>(p).size() ? "+" : "#";
  return s;
}

// most material the side to move can win by one capture
int loot(Position &p) {
  int best = 0;
  for (const auto &m : MoveList<LEGAL>(p)) if (p.capture(m) && type_of(m) == NORMAL) {
    int lo = 0; for (int t : {100, 400, 700, 1200, 2400}) if (p.see_ge(m, Value(t))) lo = t;
    best = std::max(best, lo);
  }
  return best;
}
bool sacrifice(const std::string &f, Move m) {
  Pos q(f); int got = type_of(m) == NORMAL && q.p.capture(m) ? int(PieceValue[MG][q.p.piece_on(to_sq(m))]) : 0;
  if (type_of(m) != NORMAL) return false;
  int before = 0;
  if (!q.p.checkers()) {
    std::istringstream s(f); std::string a, b, c; s >> a >> b >> c;
    Pos o(a + (b == "w" ? " b " : " w ") + c + " - 0 1"); before = loot(o.p);
  }
  q.push(m); int after = loot(q.p);
  return after - got >= 400 && after - before - got >= 400;
}

std::string grade(const std::string &f, Move m, double win, const Analysis &a, int legal, int recapSq) {
  if (legal == 1) return "forced";
  const Line &top = a.lines[0]; double loss = std::max(0., top.win - win);
  bool isTop = top.uci == UCI::move(m, false);
  // a slower mate or a lesser win is still fine, but giving up a mate is not "best"
  if (loss <= 2 && win >= 50 && (a.lines.size() < 2 || a.lines[1].win < 97) && sacrifice(f, m)) return "brilliant";
  if (isTop && a.lines.size() > 1 && top.win - a.lines[1].win >= 12) {
    Pos q(f); bool loose = q.p.capture(m) && q.p.see_ge(m, Value(100));
    if (!loose && int(to_sq(m)) != recapSq) return "great";
  }
  if (isTop || (loss <= .25 && top.mate <= 0)) return "best";
  if (loss <= 2) return "excellent";
  if (loss <= 5) return "good";
  if (loss >= 10 && top.win >= 75 && win >= 40) return "miss";
  if (loss <= 10) return "inaccuracy";
  return loss <= 20 ? "mistake" : "blunder";
}

std::string place(const std::array<char, 64> &c, bool wb) {
  std::string s;
  for (int r = 0; r < 8; r++) {
    int e = 0;
    for (int f = 0; f < 8; f++) {
      int i = r * 8 + f; char p = c[wb ? i : 63 - i];
      if (p == '.') { e++; continue; }
      if (e) { s += char('0' + e); e = 0; }
      s += p;
    }
    if (e) s += char('0' + e);
    if (r < 7) s += '/';
  }
  return s;
}
std::string expand(const std::string &b) { std::string s; for (char c : b) { if (isdigit(c)) s += std::string(c - '0', '.'); else if (c != '/') s += c; } return s; }

std::string rights(const std::string &b) {
  std::string e = expand(b), s;
  if (e[60] == 'K') { if (e[63] == 'R') s += 'K'; if (e[56] == 'R') s += 'Q'; }
  if (e[4] == 'k') { if (e[7] == 'r') s += 'k'; if (e[0] == 'r') s += 'q'; }
  return s.empty() ? "-" : s;
}
bool guessWhiteBottom(const std::array<char, 64> &c) {
  double w = 0, b = 0, nw = 0, nb = 0;
  for (int i = 0; i < 64; i++) {
    double k = tolower(c[i]) == 'p' ? 2 : tolower(c[i]) == 'k' ? 1.5 : .3;
    if (isupper(c[i])) { w += k * (i / 8); nw += k; } else if (islower(c[i])) { b += k * (i / 8); nb += k; }
  }
  return !nw || !nb || w / nw >= b / nb;
}
int capSquare(const std::string &f, Move m) { Pos q(f); return q.p.capture(m) ? int(to_sq(m)) : -1; }

// the new placement may be one or two moves on from the last one
bool follow(const std::string &want) {
  if (fen.empty()) return false;
  Pos q(fen); std::vector<Move> one;
  for (const auto &e : MoveList<LEGAL>(q.p)) one.push_back(e);
  for (Move m : one) {
    q.push(m);
    if (field(q.p.fen(), 0) == want) { last = {fen, UCI::move(m, false), san(fen, m), capSquare(fen, m)}; fen = q.p.fen(); return true; }
    q.p.undo_move(m); q.st.pop_back();
  }
  for (Move m : one) {
    q.push(m); std::string mid = q.p.fen();
    for (const auto &e : MoveList<LEGAL>(q.p)) {
      Move n = e; q.push(n); bool hit = field(q.p.fen(), 0) == want; std::string to = hit ? q.p.fen() : "";
      q.p.undo_move(n); q.st.pop_back();
      if (hit) { last = {mid, UCI::move(n, false), san(mid, n), capSquare(mid, n)}; fen = to; return true; }
    }
    q.p.undo_move(m); q.st.pop_back();
  }
  return false;
}

void fresh(const std::string &want, const vision::Reading &r) {
  last = {}; char turn = whiteBottom ? 'w' : 'b';
  if (r.start) turn = 'w';
  else {                            // two lit squares, one empty: whoever stands on the other just moved
    int lit = 0, empty = 0; char on = 0;
    for (int i = 0; i < 64; i++) if (r.lit[i]) { lit++; if (r.cells[i] == '.') empty++; else on = r.cells[i]; }
    if (lit == 2 && empty == 1) turn = isupper(on) ? 'b' : 'w';
  }
  for (char t : {turn, turn == 'w' ? 'b' : 'w'}) {
    std::string f = want + ' ' + t + ' ' + rights(want) + " - 0 1";
    if (legalFen(f)) { fen = f; return; }
  }
  fen.clear();
}
char *out(const std::ostringstream &s) { return strdup(s.str().c_str()); }

std::string state(const char *status, const vision::Reading *r) {
  std::ostringstream s;
  s << "{\"status\":\"" << status << "\",\"fen\":\"" << fen << "\",\"whiteBottom\":" << (whiteBottom ? "true" : "false")
    << ",\"mine\":" << (!fen.empty() && (field(fen, 1) == "w") == whiteBottom ? "true" : "false")
    << ",\"learned\":" << (r && r->learned ? "true" : "false") << ",\"unknown\":" << (r ? r->unknown : 0)
    << ",\"lastMove\":\"" << last.uci << "\"";
  if (r && r->board.ok) s << ",\"board\":[" << r->board.x << "," << r->board.y << "," << r->board.size << "]";
  s << "}";
  return s.str();
}
}  // namespace

extern "C" {
void ps_init(const char *path) {
  if (!ready) {
    auto *old = std::cout.rdbuf(&nullbuf);
    UCI::init(Options); PSQT::init(); Bitboards::init(); Position::init(); Bitbases::init(); Endgames::init();
    Options["Threads"] = std::string("2");   // starts the pool, which the hash table needs
    Options["Hash"] = std::string("32"); Search::clear();
    std::cout.rdbuf(old); ready = true;
  }
  reader.load(path ? path : ""); fen.clear(); pending.clear(); last = {}; cache.clear();
}

void ps_set_desktop(int on) { reader.anywhere = on; }

char *ps_frame(const uint8_t *px, int w, int h, int stride) {
  vision::Reading r = reader.read({px, w, h, stride});
  if (!r.board.ok || r.pieces < 2) { pending.clear(); return strdup(state("noboard", &r).c_str()); }
  if (r.unknown) { pending.clear(); return strdup(state(r.unknown > 2 ? "unknown" : "moving", &r).c_str()); }
  std::string seen(r.cells.begin(), r.cells.end());
  if (seen != pending) { pending = seen; pendingCount = 1; }
  else pendingCount++;
  if (pendingCount < 2 && !r.learned) return strdup(state("moving", &r).c_str());
  std::string want = place(r.cells, whiteBottom);
  if (!fen.empty() && field(fen, 0) == want) return strdup(state("same", &r).c_str());
  if (!r.start && follow(want)) return strdup(state("new", &r).c_str());
  whiteBottom = r.start ? r.startWhiteBottom : guessWhiteBottom(r.cells);
  want = place(r.cells, whiteBottom);
  if (!fen.empty() && field(fen, 0) == want) return strdup(state("same", &r).c_str());
  if (r.start) cache.clear();
  fresh(want, r);
  return strdup(state(fen.empty() ? "moving" : "new", &r).c_str());
}

char *ps_state(void) { return strdup(state("same", nullptr).c_str()); }

char *ps_analyze(int ms) {
  std::ostringstream s;
  if (fen.empty()) return strdup("{\"lines\":[]}");
  Pos root(fen); int legal = int(MoveList<LEGAL>(root.p).size());
  Analysis a;
  if (legal) {
    auto *old = std::cout.rdbuf(&nullbuf);
    Options["MultiPV"] = std::string("6");
    StateListPtr states(new std::deque<StateInfo>(1));
    Position p; p.set(fen, false, &states->back(), Threads.main());
    Search::LimitsType lim; lim.startTime = now(); lim.movetime = legal == 1 ? 50 : ms;
    Threads.start_thinking(p, states, lim, false);
    Threads.main()->wait_for_search_finished();
    std::cout.rdbuf(old);
    auto &rm = Threads.main()->rootMoves; a.depth = Threads.main()->completedDepth;
    std::vector<Move> moves;
    for (size_t i = 0; i < rm.size() && i < 6; i++) {
      Value v = rm[i].score != -VALUE_INFINITE ? rm[i].score : rm[i].previousScore;
      if (v == -VALUE_INFINITE) continue;
      Line l; Move m = rm[i].pv[0]; l.uci = UCI::move(m, false); l.san = san(fen, m);
      if (std::abs(v) >= VALUE_MATE - MAX_PLY) { l.mate = (v > 0 ? VALUE_MATE - v + 1 : -VALUE_MATE - v) / 2; l.win = v > 0 ? 100 : 0; l.cp = v > 0 ? 10000 : -10000; }
      else { l.cp = v * 100 / PawnValueEg; l.win = winChance(l.cp); }
      a.lines.push_back(l); moves.push_back(m);
    }
    for (size_t i = 0; i < a.lines.size(); i++) a.lines[i].grade = grade(fen, moves[i], a.lines[i].win, a, legal, last.capSq);
  }
  if (cache.size() > 64) cache.clear();
  cache[fen] = a;

  std::string playedGrade;
  auto it = cache.find(last.from);
  if (!last.from.empty() && it != cache.end() && !it->second.lines.empty()) {
    Pos q(last.from); std::string u = last.uci; Move m = UCI::to_move(q.p, u);
    double win = legal ? 100 - (a.lines.empty() ? 50 : a.lines[0].win) : (root.p.checkers() ? 100 : 50);
    for (auto &l : it->second.lines) if (l.uci == last.uci) win = l.win;
    if (m) playedGrade = grade(last.from, m, win, it->second, int(MoveList<LEGAL>(q.p).size()), -1);
  }
  bool white = field(fen, 1) == "w";
  s << "{\"fen\":\"" << fen << "\",\"mine\":" << (white == whiteBottom ? "true" : "false") << ",\"depth\":" << a.depth
    << ",\"over\":\"" << (legal ? "" : root.p.checkers() ? "checkmate" : "stalemate") << "\",\"played\":\"" << last.san
    << "\",\"playedGrade\":\"" << playedGrade << "\",\"lines\":[";
  for (size_t i = 0; i < a.lines.size(); i++) {
    auto &l = a.lines[i]; if (i) s << ',';
    s << "{\"uci\":\"" << l.uci << "\",\"san\":\"" << l.san << "\",\"grade\":\"" << l.grade << "\",\"cp\":" << l.cp << ",\"mate\":" << l.mate << "}";
  }
  s << "]}";
  return out(s);
}
void ps_flip(void) {
  whiteBottom = !whiteBottom; last = {}; if (fen.empty()) return;
  std::string e = expand(field(fen, 0)); std::array<char, 64> c; for (int i = 0; i < 64; i++) c[i] = e[63 - i];
  std::string b = place(c, true), f = b + (whiteBottom ? " w " : " b ") + rights(b) + " - 0 1"; fen = legalFen(f) ? f : "";
}
void ps_swap_turn(void) {
  if (fen.empty()) return; last = {};
  std::string b = field(fen, 0), f = b + (field(fen, 1) == "w" ? " b " : " w ") + rights(b) + " - 0 1"; if (legalFen(f)) fen = f;
}
void ps_forget_pieces(void) { reader.forget(); }
int ps_piece_sets(void) { return int(reader.sets()); }
void ps_free(char *s) { free(s); }
}
