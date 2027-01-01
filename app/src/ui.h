/* RetroPod shared code: display, input, drawing, settings. GPL-2.0-or-later */
#ifndef UI_H
#define UI_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "board.h"

#define RGB(r, g, b) ((uint16_t)(((r) >> 3 << 11) | ((g) >> 2 << 5) | ((b) >> 3)))

/* ---- display ---- */
bool display_open(void);
uint16_t *display_back(void);	/* PX_W x PX_H buffer, RGB565, to draw into; stride below */
extern int display_stride;	/* pixels */
void display_flip(bool wait);	/* show the back buffer; wait for the vertical blank */
void display_refresh(int millihertz);	/* 0: panel default */
void display_brightness(int level);	/* 1..10; 0: dark, where there is a way to wake up again */
double display_hz(void);	/* 0: follows the game, see display_refresh() */
void display_restore(void);	/* after sleeping */
void display_settle(void);	/* until the last picture is on the screen */

/* ---- buttons: bit numbers follow the libretro joypad ---- */
/* A south, B east, X west, Y north. Which contact belongs to which position is learned on the device */
enum { B_B, B_Y, B_SELECT, B_START, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_X, B_L, B_R, B_MENU, B_COUNT };
#define BTN(b) (1u << (b))
extern unsigned held, pressed;	/* pressed: went down since the last poll, with repeat for directions */
void input_open(void);
void input_poll(void);
/* Raw face buttons, for learning: waits for nothing, returns the code of one that went down, or 0 */
int input_face(void);
void input_drain(void);	/* forgets what has happened since the last poll */
bool input_idle(int ms);	/* sleeps until a button event or timeout; true on timeout */

double now(void);
/* A thread with a small stack: the usual 8 MB would exceed the limit that the player sets itself */
bool run_aside(void *(*work)(void *), void *arg);

/* ---- drawing into a canvas ---- */
/* The canvas is made of pixels; all positions and sizes are units, see board.h */
typedef struct { uint16_t *px; int stride, w, h; } canvas_t;
enum { FONT_TEXT, FONT_BOLD, FONT_TITLE };
extern int text_alpha;	/* 0..256, for all text that follows */
void fill(canvas_t *c, int x, int y, int w, int h, uint16_t color);
void shade(canvas_t *c, int x, int y, int w, int h, uint16_t color, int alpha);	/* 0..256 */
void shade_px(canvas_t *c, int x, int y, int w, int h, uint16_t color, int alpha);	/* the same in pixels */
int text_width(int font, int size, const char *s);
int text(canvas_t *c, int font, int size, int x, int y, uint16_t color, const char *s);	/* y: baseline */
/* Wraps to max_w, draws up to max_lines with an ellipsis, starting at line `skip`.
 * A negative max_lines leaves the ellipsis out. Returns the number of all lines. */
int text_wrap(canvas_t *c, int font, int size, int x, int y, int line_h, int max_w, int max_lines,
	      int skip, uint16_t color, const char *s);

/* ---- settings kept on the card ---- */
enum { SCALE_FIT, SCALE_FULL, SCALE_ORIGINAL, SCALE_COUNT };
enum { SHOW_ALL, SHOW_FAVORITES, SHOW_COUNT };
typedef struct { int scaling, smooth, volume, brightness, speed; int face[4]; bool face_known; int filter; } settings_t;	/* filter: which games the shelf shows; face: codes of A, B, X, Y */
extern settings_t settings;
void settings_load(const char *games_dir);
/* From here on this is about one game: what is changed belongs to it alone, and what it has not
 * changed follows the settings of the shelf. name: the game's file */
void settings_for_game(const char *games_dir, const char *name);
void settings_save(void);
void settings_apply(void);	/* volume, brightness and, in a game, speed */
void cpu_fast(bool on);
/* Writes one line of the shelf's settings, in the background, without touching the rest */
void settings_store(const char *name, int value);
void settings_flush(void);
bool write_file(const char *path, const void *data, size_t len);	/* safe against power loss */
void *read_file(const char *path, size_t *len);

/* ---- look ---- */
#define C_BG RGB(16, 17, 22)
#define C_PANEL RGB(30, 32, 41)
#define C_TEXT RGB(240, 240, 236)
#define C_DIM RGB(158, 162, 176)
#endif
