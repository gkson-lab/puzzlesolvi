#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/// all calls must come from one serial queue. returned strings are json, free with ps_free.
void ps_init(const char *templates_path);
/// look for the board anywhere on a big screen, not just where a phone puts it.
void ps_set_desktop(int on);
/// one screen frame, rgba8.
char *ps_frame(const uint8_t *rgba, int width, int height, int stride);
/// the current position, same json as ps_frame.
char *ps_state(void);
/// search the current position for `ms` and grade the moves.
char *ps_analyze(int ms);
/// turn the board round when it guessed the wrong side.
void ps_flip(void);
/// swap whose turn it is, when it guessed wrong.
void ps_swap_turn(void);
void ps_forget_pieces(void);
int ps_piece_sets(void);
void ps_free(char *s);
#ifdef __cplusplus
}
#endif
