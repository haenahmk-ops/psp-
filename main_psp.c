/* PSP entry point for TEDDY'S BIG ADVENTURE */
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspge.h>
#include <psppower.h>
#include <stdint.h>
#include "game.h"

PSP_MODULE_INFO("TeddyNeonCity", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

/* 섬 지도는 이 숫자로 만들어져요. 바꾸면 완전히 다른 섬이 나와요! */
#define WORLD_SEED 0x7EDDu

static volatile int running = 1;

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1; (void)arg2; (void)common;
    running = 0;
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
}

int main(void) {
    setup_callbacks();
    scePowerSetClockFrequency(333, 333, 166);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    /* two 512-wide 32-bit framebuffers in VRAM (cached address, flushed each frame) */
    uint32_t *vram = (uint32_t *)sceGeEdramGetAddr();
    uint32_t *fbuf[2] = { vram, vram + 512 * 272 };
    int back = 1;

    sceDisplaySetMode(0, SCREEN_W, SCREEN_H);
    sceDisplaySetFrameBuf(fbuf[0], 512, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);

    game_init(WORLD_SEED);

    SceCtrlData pad;
    while (running) {
        sceCtrlReadBufferPositive(&pad, 1);
        Input in;
        in.buttons = 0;
        if (pad.Buttons & PSP_CTRL_UP) in.buttons |= BTN_UP;
        if (pad.Buttons & PSP_CTRL_DOWN) in.buttons |= BTN_DOWN;
        if (pad.Buttons & PSP_CTRL_LEFT) in.buttons |= BTN_LEFT;
        if (pad.Buttons & PSP_CTRL_RIGHT) in.buttons |= BTN_RIGHT;
        if (pad.Buttons & PSP_CTRL_CROSS) in.buttons |= BTN_CROSS;
        if (pad.Buttons & PSP_CTRL_CIRCLE) in.buttons |= BTN_CIRCLE;
        if (pad.Buttons & PSP_CTRL_SQUARE) in.buttons |= BTN_SQUARE;
        if (pad.Buttons & PSP_CTRL_TRIANGLE) in.buttons |= BTN_TRIANGLE;
        if (pad.Buttons & PSP_CTRL_START) in.buttons |= BTN_START;
        if (pad.Buttons & PSP_CTRL_SELECT) in.buttons |= BTN_SELECT;
        in.ax = (int)pad.Lx - 128;
        in.ay = (int)pad.Ly - 128;

        game_update(&in);
        game_render(fbuf[back], 512);

        sceKernelDcacheWritebackInvalidateAll();
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(fbuf[back], 512, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_IMMEDIATE);
        back ^= 1;
    }

    sceKernelExitGame();
    return 0;
}
