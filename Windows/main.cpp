// puzzlesolvi for windows. scans the screen, lists graded moves, and draws the best one on top of the game.
#define UNICODE
#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <algorithm>
using std::max; using std::min;
#include <gdiplus.h>
#include <shlobj.h>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "../Core/include/puzzlesolvi.h"
using namespace Gdiplus;
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x11
#endif

namespace {
struct Move { std::string uci, san, grade; int cp = 0, mate = 0; };
struct Advice {
  std::string status = "noboard", board, played, playedGrade, over;
  bool whiteBottom = true, mine = false, thinking = false, learned = false;
  std::vector<Move> moves; RECT where{};
};

// the core speaks a small fixed json, so this is all the parsing it needs
std::string text(const std::string &j, const std::string &key) {
  size_t a = j.find("\"" + key + "\":"); if (a == std::string::npos) return "";
  a += key.size() + 3;
  if (j[a] == '"') return j.substr(a + 1, j.find('"', a + 1) - a - 1);
  return j.substr(a, j.find_first_of(",}]", a) - a);
}
bool flag(const std::string &j, const char *k) { return text(j, k) == "true"; }
std::string take(char *c) { std::string s = c ? c : ""; ps_free(c); return s; }

const COLORREF kCanvas = RGB(0x0b, 0x0b, 0x0d);
Color rgb(unsigned h, BYTE a = 255) { return Color(a, h >> 16 & 255, h >> 8 & 255, h & 255); }
const unsigned kText = 0xf3f1ec, kMuted = 0xa6a3ab, kLine = 0x2a2a31, kRaise = 0x1a1a1f, kAccent = 0x8fd3ff, kDark = 0x0b0b0d;
struct Grade { unsigned color; const wchar_t *mark; };
Grade gradeOf(const std::string &g) {      // same names and colours as gk chess
  if (g == "brilliant") return {0x2ad1c9, L"!!"}; if (g == "great") return {0x6ea8ff, L"!"};
  if (g == "best") return {0x8bd35b, L"\u2605"};  if (g == "excellent") return {0x5fc98c, L"\u2713\u2713"};
  if (g == "good") return {0xa8c48e, L"\u2713"};  if (g == "forced") return {0xa6a3ab, L"\u2192"};
  if (g == "inaccuracy") return {0xf2c94c, L"?!"}; if (g == "mistake") return {0xf59e4c, L"?"};
  if (g == "miss") return {0xff7aa2, L"\u2715"};  if (g == "blunder") return {0xff5c5c, L"??"};
  return {0xa6a3ab, L"..."};
}
bool worth(const Move &m) { return m.grade != "miss" && m.grade != "blunder" && m.grade != "mistake" && m.grade != "inaccuracy"; }
std::wstring wide(const std::string &s) { return std::wstring(s.begin(), s.end()); }
std::wstring score(const Move &m) {
  wchar_t b[32];
  if (m.mate) swprintf(b, 32, m.mate > 0 ? L"mate in %d" : L"mated in %d", std::abs(m.mate)); else swprintf(b, 32, L"%+.1f", m.cp / 100.0);
  return b;
}

HWND win, overlay; Image *pieces[2][6]; float dpi = 1;
std::mutex lock; std::condition_variable wake; std::vector<std::function<void()>> todo;
Advice shown; std::atomic<bool> quit{false}, paused{false}, arrow{true}; std::atomic<int> thinkMs{1000};
std::wstring testOut;

// ---- the solver thread ----
void publish(const Advice &a) { { std::lock_guard<std::mutex> g(lock); shown = a; } PostMessage(win, WM_APP, 0, 0); }

void think(Advice &a) {
  a.thinking = true; publish(a);
  std::string j = take(ps_analyze(thinkMs)), s = take(ps_state()), fen = text(s, "fen");
  a.thinking = false; a.moves.clear();
  a.board = fen.substr(0, fen.find(' ')); a.whiteBottom = flag(s, "whiteBottom"); a.mine = flag(j, "mine");
  a.played = text(j, "played"); a.playedGrade = text(j, "playedGrade"); a.over = text(j, "over");
  size_t p = j.find("\"lines\":[");
  while (p != std::string::npos && (p = j.find("{\"uci\"", p)) != std::string::npos) {
    std::string l = j.substr(p, j.find('}', p) - p + 1);
    a.moves.push_back({text(l, "uci"), text(l, "san"), text(l, "grade"), atoi(text(l, "cp").c_str()), atoi(text(l, "mate").c_str())}); p++;
  }
  if (a.moves.size() > 1) std::stable_partition(a.moves.begin() + 1, a.moves.end(), [](const Move &m) { return m.grade == "brilliant" || m.grade == "great"; });
  publish(a);
}

void solve() {
  wchar_t dir[MAX_PATH]; SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, dir);
  std::wstring d = std::wstring(dir) + L"\\puzzlesolvi"; CreateDirectoryW(d.c_str(), nullptr);
  wchar_t brief[MAX_PATH]; GetShortPathNameW(d.c_str(), brief, MAX_PATH);          // the core opens files by ansi path
  char path[MAX_PATH]; WideCharToMultiByte(CP_ACP, 0, brief, -1, path, MAX_PATH, nullptr, nullptr);
  ps_init((std::string(path) + "\\pieces.bin").c_str()); ps_set_desktop(1);

  HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen); HBITMAP bmp = nullptr; uint32_t *bits = nullptr; int W = 0, H = 0;
  Advice a; int misses = 0;
  while (!quit) {
    std::vector<std::function<void()>> jobs;
    { std::unique_lock<std::mutex> g(lock); wake.wait_for(g, std::chrono::milliseconds(a.board.empty() ? 500 : 200), [] { return quit || !todo.empty(); }); jobs.swap(todo); }
    if (quit) break;
    for (auto &f : jobs) f();
    if (!jobs.empty() && !a.board.empty()) think(a);
    if (paused) continue;
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN), w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w != W || h != H) {
      BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
      HBITMAP n = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, (void **)&bits, nullptr, 0); if (!n) continue;
      SelectObject(mem, n); if (bmp) DeleteObject(bmp); bmp = n; W = w; H = h;
    }
    if (!BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY)) continue;       // screen locked, or a uac prompt
    GdiFlush();
    for (size_t i = 0, n = size_t(w) * h; i < n; i++) { uint32_t p = bits[i]; bits[i] = (p & 0xff00ff00) | (p >> 16 & 255) | (p & 255) << 16; }
    std::string s = take(ps_frame((uint8_t *)bits, w, h, w * 4)), st = text(s, "status");
    SecureZeroMemory(bits, size_t(w) * h * 4);         // read, so gone. a grab never outlives the read, or touches the disk
    size_t b = s.find("\"board\":["); float bx = 0, by = 0, bs = 0;
    if (b != std::string::npos) sscanf(s.c_str() + b + 9, "%f,%f,%f", &bx, &by, &bs);
    RECT at = {LONG(x + bx), LONG(y + by), LONG(x + bx + bs), LONG(y + by + bs)};
    if (flag(s, "learned")) a.learned = true;
    if (st == "new") { misses = 0; a.status = st; a.where = at; think(a); }
    else if (st == "same") {
      misses = 0; bool moved = std::abs(at.left - a.where.left) > 1 || std::abs(at.top - a.where.top) > 1 || std::abs(at.right - a.where.right) > 2;
      a.status = st; if (moved) a.where = at;
      if (a.board.empty()) think(a); else if (moved) publish(a);
    } else if (st != "moving" && ++misses == 4) { bool l = a.learned; a = {}; a.learned = l; a.status = st; publish(a); }
  }
  if (bmp) DeleteObject(bmp); DeleteDC(mem); ReleaseDC(nullptr, screen);
}
void ask(std::function<void()> f) { { std::lock_guard<std::mutex> g(lock); todo.push_back(f); } wake.notify_one(); }

// ---- drawing ----
PointF spot(const Advice &a, const char *q) { float f = q[0] - 'a', r = '8' - q[1]; return a.whiteBottom ? PointF(f, r) : PointF(7 - f, 7 - r); }
void drawArrow(Graphics &g, const Advice &a, const Move &m, float x, float y, float s) {
  PointF p = spot(a, m.uci.c_str()), q = spot(a, m.uci.c_str() + 2);
  p = {x + (p.X + .5f) * s, y + (p.Y + .5f) * s}; q = {x + (q.X + .5f) * s, y + (q.Y + .5f) * s};
  float d = max(1.f, std::hypot(q.X - p.X, q.Y - p.Y)), ux = (q.X - p.X) / d, uy = (q.Y - p.Y) / d, h = s * .42f, t = s * .085f;
  PointF n(q.X - ux * h, q.Y - uy * h);
  auto o = [&](PointF c, float k) { return PointF(c.X - uy * k, c.Y + ux * k); };
  PointF v[7] = {o(p, t), o(n, t), o(n, h * .75f), q, o(n, -h * .75f), o(n, -t), o(p, -t)};
  Pen edge(rgb(kDark), max(2.f, s * .06f)); edge.SetLineJoin(LineJoinRound); SolidBrush fill(rgb(gradeOf(m.grade).color));
  g.DrawPolygon(&edge, v, 7); g.FillPolygon(&fill, v, 7);
}
void label(Graphics &g, const std::wstring &s, float x, float y, float w, float px, unsigned color, bool bold = false, StringAlignment al = StringAlignmentNear, const wchar_t *face = L"Segoe UI", float h = 0) {
  Font f(face, px, bold ? FontStyleBold : FontStyleRegular, UnitPixel); SolidBrush b(rgb(color)); StringFormat sf; sf.SetAlignment(al);
  if (h) sf.SetLineAlignment(StringAlignmentCenter);
  g.DrawString(s.c_str(), -1, &f, RectF(x, y, w, h ? h : px * 4), &sf, &b);
}
void badge(Graphics &g, const std::string &grade, float x, float y, float d) {
  Grade k = gradeOf(grade); SolidBrush b(rgb(k.color)); g.FillEllipse(&b, x, y, d, d);
  label(g, k.mark, x - d, y, d * 3, d * (wcslen(k.mark) > 1 && k.mark[0] == 0x2713 ? .42f : .55f), kDark, true, StringAlignmentCenter, L"Segoe UI Symbol", d);
}

const int kW = 360, kH = 716;                 // client size at 96 dpi
struct Item { int id; float y; const wchar_t *name; };
const Item kRows[] = {{1, 496, L"arrow on the game"}, {2, 540, L"thinking time"}, {3, 584, L"board is upside down"}, {4, 628, L"it's the other side's turn"}, {5, 672, L"forget learned piece sets"}};
DWORD forgetArmed = 0;

void paint(Graphics &g, const Advice &a) {
  g.ScaleTransform(dpi, dpi); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetInterpolationMode(InterpolationModeHighQualityBicubic); g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
  SolidBrush bg(rgb(kDark)), light(rgb(0xdcd8cf)), dark(rgb(0x65707f)); g.FillRectangle(&bg, 0, 0, kW, kH);
  float B = 280, bx = (kW - B) / 2, s = B / 8;
  std::string cells; for (char c : a.board) { if (c >= '1' && c <= '8') cells += std::string(c - '0', '.'); else if (c != '/') cells += c; }
  cells.resize(64, '.');
  g.SetSmoothingMode(SmoothingModeNone);
  for (int i = 0; i < 64; i++) g.FillRectangle((i / 8 + i % 8) % 2 ? &dark : &light, bx + i % 8 * s, 16 + i / 8 * s, s, s);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  for (int i = 0; i < 64; i++) {
    char c = cells[a.whiteBottom ? i : 63 - i]; if (c == '.') continue;
    const char *k = "PNBRQK"; g.DrawImage(pieces[c > 'Z'][strchr(k, toupper(c)) - k], bx + i % 8 * s, 16 + i / 8 * s, s, s);
  }
  if (a.mine && !a.moves.empty() && !a.thinking) drawArrow(g, a, a.moves[0], bx, 16, s);

  float y = 308; std::wstring head;
  if (paused) head = L"paused.";
  else if (a.status == "unknown") head = L"i haven't seen these pieces before. start a new game once, from the opening position, and i'll learn them.";
  else if (a.board.empty()) head = a.thinking ? L"thinking." : L"looking for a chess board on your screen.";
  else if (!a.over.empty()) head = wide(a.over) + L".";
  else if (a.thinking) head = L"thinking.";
  else head = a.mine ? L"your move." : L"bot's move.";
  label(g, head, 16, y, kW - 32, 15, kMuted); y += 28;
  auto row = [&](const std::string &san, const std::string &gr, const std::wstring &right, bool big) {
    float d = big ? 26 : 20; badge(g, gr, 20 + (26 - d) / 2, y, d);
    label(g, wide(san), 54, y, 120, big ? 24.f : 16.f, kText, true, StringAlignmentNear, L"Segoe UI", d);
    label(g, wide(gr), big ? 158 : 130, y, 110, 14, gradeOf(gr).color, false, StringAlignmentNear, L"Segoe UI", d);
    label(g, right, kW - 136, y, 120, 14, kMuted, false, StringAlignmentFar, L"Segoe UI", d); y += big ? 36 : 25;
  };
  if (!a.thinking && !paused) {
    if (a.mine) for (size_t i = 0; i < a.moves.size() && i < 5; i++) row(a.moves[i].san, a.moves[i].grade, score(a.moves[i]), i == 0);
    else if (!a.playedGrade.empty()) row(a.played, a.playedGrade, L"you played", true);
  }
  Pen line(rgb(kLine));
  for (auto &r : kRows) {
    g.DrawLine(&line, 16.f, r.y, kW - 16.f, r.y); bool off = (r.id == 3 || r.id == 4) && a.board.empty();
    bool armed = r.id == 5 && GetTickCount() < forgetArmed;
    label(g, armed ? L"press again to forget" : r.name, 16, r.y, 240, 15, armed ? 0xff8fa3 : off ? 0x65626b : kText, false, StringAlignmentNear, L"Segoe UI", 44);
    std::wstring v = r.id == 1 ? (arrow ? L"on" : L"off") : r.id == 2 ? (thinkMs == 500 ? L"0.5 s" : thinkMs == 1000 ? L"1 s" : L"3 s") : L"";
    if (!v.empty()) label(g, v, kW - 116, r.y, 100, 15, kAccent, false, StringAlignmentFar, L"Segoe UI", 44);
  }
}

void drawOverlay(const Advice &a) {
  int S = a.where.right - a.where.left;
  if (!arrow || paused || a.thinking || !a.mine || a.moves.empty() || a.board.empty() || S < 50) { ShowWindow(overlay, SW_HIDE); return; }
  Bitmap b(S, S, PixelFormat32bppPARGB);
  { Graphics g(&b); g.SetSmoothingMode(SmoothingModeAntiAlias); float s = S / 8.f;
    int n = 0; std::vector<Move> draw; for (auto &m : a.moves) if ((&m == &a.moves[0] || m.grade == "brilliant" || m.grade == "great") && n++ < 2) draw.push_back(m);
    for (size_t i = draw.size(); i-- > 0;) {
      drawArrow(g, a, draw[i], 0, 0, s); PointF q = spot(a, draw[i].uci.c_str() + 2);
      badge(g, draw[i].grade, min((q.X + .68f) * s, S - s * .4f), max(0.f, (q.Y - .06f) * s), s * .4f);
    } }
  HBITMAP h; b.GetHBITMAP(Color(0, 0, 0, 0), &h); HDC sc = GetDC(nullptr), m = CreateCompatibleDC(sc); HGDIOBJ old = SelectObject(m, h);
  POINT to = {a.where.left, a.where.top}, from = {0, 0}; SIZE z = {S, S}; BLENDFUNCTION f = {AC_SRC_OVER, 0, 235, AC_SRC_ALPHA};
  UpdateLayeredWindow(overlay, sc, &to, &z, m, &from, 0, &f, ULW_ALPHA); ShowWindow(overlay, SW_SHOWNOACTIVATE);
  SetWindowPos(overlay, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  SelectObject(m, old); DeleteObject(h); DeleteDC(m); ReleaseDC(nullptr, sc);
}

// ---- windows ----
void savePicture(const Advice &a) {           // for ci: write what the window shows, and quit
  Bitmap b(int(kW * dpi), int(kH * dpi), PixelFormat32bppARGB); { Graphics g(&b); paint(g, a); }
  CLSID png; CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}", &png); b.Save(testOut.c_str(), &png, nullptr);
  FILE *f = _wfopen((testOut + L".txt").c_str(), L"w");
  fprintf(f, "%s %s %s at %ld,%ld,%ld overlay %d\n", a.board.c_str(), a.moves.empty() ? "-" : a.moves[0].san.c_str(), a.moves.empty() ? "-" : a.moves[0].grade.c_str(), a.where.left, a.where.top, a.where.right - a.where.left, IsWindowVisible(overlay) != 0);
  fclose(f); SetTimer(win, 9, 1500, nullptr);
}
void click(float x, float y) {
  Advice a; { std::lock_guard<std::mutex> g(lock); a = shown; }
  for (auto &r : kRows) if (y >= r.y && y < r.y + 44) {
    if (r.id == 1) arrow = !arrow;
    if (r.id == 2) { thinkMs = thinkMs == 500 ? 1000 : thinkMs == 1000 ? 3000 : 500; }
    if (r.id == 3 && !a.board.empty()) ask([] { ps_flip(); });
    if (r.id == 4 && !a.board.empty()) ask([] { ps_swap_turn(); });
    if (r.id == 5) { if (GetTickCount() < forgetArmed) { forgetArmed = 0; ask([] { ps_forget_pieces(); }); } else { forgetArmed = GetTickCount() + 3000; SetTimer(win, 1, 3100, nullptr); } }
    drawOverlay(a); InvalidateRect(win, nullptr, FALSE);
  }
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_APP: { Advice a; { std::lock_guard<std::mutex> g(lock); a = shown; }
      drawOverlay(a); InvalidateRect(h, nullptr, FALSE); if (!testOut.empty() && !a.moves.empty() && !a.thinking) savePicture(a); return 0; }
    case WM_TIMER: KillTimer(h, w); if (w == 9) DestroyWindow(h); else InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p; HDC d = BeginPaint(h, &p); RECT r; GetClientRect(h, &r); Bitmap b(max(1L, r.right), max(1L, r.bottom)); Advice a; { std::lock_guard<std::mutex> g(lock); a = shown; }
      { Graphics g(&b); paint(g, a); } Graphics(d).DrawImage(&b, 0, 0); EndPaint(h, &p); return 0; }
    case WM_LBUTTONUP: click(GET_X_LPARAM(l) / dpi, GET_Y_LPARAM(l) / dpi); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT) { POINT p; GetCursorPos(&p); ScreenToClient(h, &p); SetCursor(LoadCursor(nullptr, p.y / dpi >= kRows[0].y ? IDC_HAND : IDC_ARROW)); return TRUE; } break;
    case WM_DPICHANGED: { dpi = HIWORD(w) / 96.f; RECT *r = (RECT *)l; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_SIZE: paused = w == SIZE_MINIMIZED; { Advice a; { std::lock_guard<std::mutex> g(lock); a = shown; } if (overlay) drawOverlay(a); } return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
}  // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
  int argc; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc); if (argc > 2 && !wcscmp(argv[1], L"--picture")) testOut = argv[2];
  GdiplusStartupInput in; ULONG_PTR token; GdiplusStartup(&token, &in, nullptr);
  for (int c = 0; c < 2; c++) for (int i = 0; i < 6; i++) {
    HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(100 + c * 10 + i), RT_RCDATA); DWORD n = SizeofResource(inst, r);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, n); memcpy(GlobalLock(mem), LockResource(LoadResource(inst, r)), n); GlobalUnlock(mem);
    IStream *s; CreateStreamOnHGlobal(mem, TRUE, &s); pieces[c][i] = Image::FromStream(s);
  }
  WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1)); wc.lpszClassName = L"puzzlesolvi"; wc.hbrBackground = CreateSolidBrush(kCanvas); RegisterClassW(&wc);
  WNDCLASSW ov{}; ov.lpfnWndProc = DefWindowProcW; ov.hInstance = inst; ov.lpszClassName = L"puzzlesolvi-arrow"; RegisterClassW(&ov);
  dpi = GetDpiForSystem() / 96.f; DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  RECT r = {0, 0, int(kW * dpi), int(kH * dpi)}, area; AdjustWindowRectExForDpi(&r, style, FALSE, WS_EX_TOPMOST, UINT(dpi * 96)); SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
  win = CreateWindowExW(WS_EX_TOPMOST, L"puzzlesolvi", L"puzzlesolvi", style, area.right - (r.right - r.left) - 16, max(area.top, area.bottom - (r.bottom - r.top) - 16), r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
  overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"puzzlesolvi-arrow", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);
  // the app must not read its own board or arrow, so both windows stay out of screen captures
  BOOL dark = TRUE; if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) if (auto f = (HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD))(void *)GetProcAddress(dwm, "DwmSetWindowAttribute")) f(win, 20, &dark, sizeof dark);
  if (!SetWindowDisplayAffinity(win, WDA_EXCLUDEFROMCAPTURE) || !SetWindowDisplayAffinity(overlay, WDA_EXCLUDEFROMCAPTURE)) {
    MessageBoxW(nullptr, L"this needs windows 10 version 2004 or newer.", L"puzzlesolvi", MB_OK); return 1;
  }
  ShowWindow(win, show); std::thread t(solve);
  MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
  quit = true; wake.notify_one(); t.join(); GdiplusShutdown(token); ExitProcess(0);
}
