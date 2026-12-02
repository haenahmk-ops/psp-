#ifndef TEDDY_DOG_H
#define TEDDY_DOG_H
#include <stdint.h>

/* Teddy sprite frame size (unit space at scale 1) and feet anchor */
#define DOG_W 64
#define DOG_H 52
#define DOG_ANCHOR_X 32
#define DOG_ANCHOR_Y 50

enum {
    DF_WALK = 0,   /* 8 frames */
    DF_RUN = 8,    /* 8 frames */
    DF_IDLE = 16,  /* 4 frames */
    DF_JUMP = 20,
    DF_FALL = 21,
    DF_SIT = 22,   /* 2 frames */
    DF_LIE = 24,   /* 2 frames */
    DF_BARK = 26,  /* 2 frames */
    DF_COUNT = 28
};

/* Renders frame `idx` into out (w*h RGBA pixels, 0xAABBGGRR), scale 1 = DOG_W x DOG_H */
void dog_render_frame(int idx, uint32_t *out, int w, int h, float scale);

#endif
