#ifndef TEDDY_GAME_H
#define TEDDY_GAME_H

#include <stdint.h>

#define SCREEN_W 480
#define SCREEN_H 272

enum {
    BTN_UP = 1, BTN_DOWN = 2, BTN_LEFT = 4, BTN_RIGHT = 8,
    BTN_CROSS = 16, BTN_CIRCLE = 32, BTN_SQUARE = 64, BTN_TRIANGLE = 128,
    BTN_START = 256, BTN_SELECT = 512
};

typedef struct {
    uint32_t buttons;
    int ax, ay; /* analog stick, -128..127 */
} Input;

void game_init(uint32_t seed);
void game_update(const Input *in);
/* fb: 32-bit pixels (PSP 8888 = 0xAABBGGRR), stride in pixels */
void game_render(uint32_t *fb, int stride);

#endif
