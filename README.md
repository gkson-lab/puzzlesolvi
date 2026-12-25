# puzzlesolvi

an iphone app that watches your screen, finds the chess board, and puts the best move in the dynamic island and
on the lock screen. every move gets a grade (brilliant, great, best, blunder...), and so does the move you just played.
for puzzles and games against bots. using it against people is cheating and gets accounts banned.

everything runs on the phone: no server, no account, frames are never saved.

## windows

get `puzzlesolvi.exe` from the newest "windows" [release](https://github.com/gkson-lab/puzzlesolvi/releases) and run it. it finds
a chess board anywhere on your screen, draws the best move on top of it, and lists the others with their grades. it isn't
code signed, so windows asks once: more info, run anyway. needs windows 10 (2004) or newer.

a screen grab is wiped from memory as soon as the board has been read, and never touches the disk. the only file it keeps is the piece shapes it has learned
(`%LOCALAPPDATA%\\puzzlesolvi`, 200 kb at most). its own window and arrow don't show up in screen captures, or it would read its own board.

## install on an iphone

get `puzzlesolvi.ipa` from the newest [release](https://github.com/gkson-lab/puzzlesolvi/releases). it's unsigned, so it has
to go through a sideloader that signs it with your apple id:

- **windows:** [sideloadly](https://sideloadly.io). plug the phone in, drop the ipa in, start.
- **on the phone:** sidestore or altstore, if you already have one. when it asks about app extensions, **keep them**.
  the screen reader and the live activity are extensions.

then on the phone: settings, privacy & security, developer mode, on. and settings, general, vpn & device management, trust
your apple id. with a free apple id the app has to be re-signed every 7 days.

## use

1. open puzzlesolvi, press **start watching**, then start broadcast.
2. go to your chess app. first time with a new piece set, open a new game once from the starting position so it can
   learn what the pieces look like. the lichess default set is built in.
3. play. the move shows up in the island, and pops out when it's your turn.

if it reads the board upside down or has the wrong side to move (possible when it joins halfway through), there are two
buttons for that in the app. it can't know about castling rights or en passant from before it started watching.

## how it works

| part | what it does |
|---|---|
| `Broadcast/` | screen recording extension. shrinks frames, sends them to the app over loopback |
| `Core/vision.cpp` | finds the board, reads the pieces, learns new sets |
| `Core/engine.cpp` | follows the game, runs stockfish 11, grades moves with gk chess's rules |
| `App/` | keeps it all running in the background, and the one screen |
| `Windows/` | the windows app |
| `Widget/`, `Shared/` | the live activity |

`make -j4 && python3 Tests/test_core.py` tests the core (needs node with playwright, python-chess and pillow). github
actions builds the ipa on every push to main.

## license

gpl v3, because stockfish is (`Core/stockfish/Copying.txt`). pieces are cburnett, gpl v2 or later (`Tests/pieces/LICENSE.md`).
