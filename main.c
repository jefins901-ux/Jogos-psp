/*
 * Estrada Aberta - versao PSP (homebrew, pspdev/PSPSDK)
 * Pseudo-3D: estrada em perspectiva com curvas, carro, direcao e freio.
 * Tela 480x272, framebuffer 8888 em VRAM, dois buffers.
 */
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <math.h>
#include <stddef.h>

PSP_MODULE_INFO("EstradaAberta", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

#define SW        480
#define SH        272
#define STRIDE    512
#define HOR       110           /* linha do horizonte */
#define HGT       162           /* linhas de estrada abaixo do horizonte */
#define K_DIST    60000.0f      /* distancia = K_DIST / linhas */
#define NSEG      400
#define SEGLEN    200.0f
#define MAXV      60.0f
#define PI_COL(r,g,b) (0xFF000000u | ((unsigned)(b)<<16) | ((unsigned)(g)<<8) | (unsigned)(r))

static unsigned int *vram_buf[2];
static float curve[NSEG];
static float playerZ = 0.0f, playerX = 0.0f, speed = 0.0f;
static int exitRequested = 0;

/* ---- callbacks de saida (HOME) ---- */
static int exit_cb(int arg1, int arg2, void *common) { (void)arg1; (void)arg2; (void)common; exitRequested = 1; sceKernelExitGame(); return 0; }
static int callback_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("exit_cb", exit_cb, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}
static int setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, NULL);
    if (thid >= 0) sceKernelStartThread(thid, 0, NULL);
    return thid;
}

/* ---- pista: trechos de curva ---- */
static void build_track(void) {
    for (int i = 0; i < NSEG; i++) {
        float c = 0.0f;
        if (i > 60  && i < 140) c =  0.9f;
        if (i > 180 && i < 240) c = -0.7f;
        if (i > 280 && i < 340) c =  1.1f;
        if (i > 360 && i < 395) c = -0.5f;
        curve[i] = c;
    }
}

/* ---- desenho de um quadro no buffer ---- */
static void draw_frame(unsigned int *fb) {
    const unsigned int SKY   = PI_COL(120, 190, 240);
    const unsigned int GRASS1 = PI_COL(60, 150, 60), GRASS2 = PI_COL(50, 130, 50);
    const unsigned int ROAD1 = PI_COL(105, 105, 110), ROAD2 = PI_COL(95, 95, 100);
    const unsigned int RUMB1 = PI_COL(230, 40, 40),   RUMB2 = PI_COL(240, 240, 240);
    const unsigned int CAR   = PI_COL(200, 30, 30),   GLASS = PI_COL(30, 40, 60);

    for (int y = 0; y < HOR; y++)
        for (int x = 0; x < SW; x++) fb[y * STRIDE + x] = SKY;

    int seg_base = (int)(playerZ / SEGLEN);
    for (int y = HOR; y < SH; y++) {
        int yy = y - HOR + 1;
        float dist = K_DIST / (float)yy;
        int seg = (seg_base + (int)(dist / SEGLEN)) % NSEG;
        if (seg < 0) seg += NSEG;
        float halfW = (float)yy * 1.4f;
        if (halfW > 240.0f) halfW = 240.0f;
        float curveOff = curve[seg] * (1.0f - (float)yy / (float)HGT) * 180.0f;
        float cx = 240.0f - playerX * halfW * 0.5f + curveOff;
        int stripe = (seg / 2) & 1;
        int rumble = (int)(halfW * 0.12f);
        unsigned int *row = &fb[y * STRIDE];
        for (int x = 0; x < SW; x++) {
            float d = (float)x - cx;
            if (d < -halfW || d > halfW) {
                row[x] = stripe ? GRASS1 : GRASS2;
            } else if (d < -halfW + rumble || d > halfW - rumble) {
                row[x] = stripe ? RUMB1 : RUMB2;
            } else {
                row[x] = stripe ? ROAD1 : ROAD2;
            }
        }
    }

    /* carro fixo na parte de baixo */
    for (int y = 230; y < 262; y++)
        for (int x = 210; x < 270; x++) fb[y * STRIDE + x] = CAR;
    for (int y = 230; y < 242; y++)
        for (int x = 218; x < 262; x++) fb[y * STRIDE + x] = GLASS;

    /* barra de progresso da pista */
    int prog = (int)((playerZ / (NSEG * SEGLEN)) * 460.0f);
    for (int y = 4; y < 10; y++)
        for (int x = 10; x < 10 + prog; x++) fb[y * STRIDE + x] = PI_COL(255, 220, 0);
}

/* ---- fisica e controles ---- */
static void update(void) {
    SceCtrlData pad;
    sceCtrlReadBufferPositive(&pad, 1);

    int acc = (pad.Buttons & PSP_CTRL_CROSS) != 0;
    int brk = (pad.Buttons & PSP_CTRL_SQUARE) != 0;

    float st = ((float)pad.Lx - 128.0f) / 128.0f;
    if (pad.Buttons & PSP_CTRL_LEFT)  st = -1.0f;
    if (pad.Buttons & PSP_CTRL_RIGHT) st =  1.0f;
    if (fabsf(st) < 0.15f) st = 0.0f;

    if (acc) speed += 0.5f;
    if (brk) speed -= 1.2f;
    else     speed -= 0.05f;
    if (speed < 0.0f) speed = 0.0f;
    if (speed > MAXV) speed = MAXV;

    int seg = ((int)(playerZ / SEGLEN)) % NSEG;
    playerX += st * speed * 0.02f;
    playerX -= curve[seg] * speed * 0.012f;          /* a curva empurra o carro */
    if (fabsf(playerX) > 1.0f) speed *= 0.97f;       /* fora da pista perde velocidade */
    if (playerX >  2.0f) playerX =  2.0f;
    if (playerX < -2.0f) playerX = -2.0f;

    playerZ += speed;
    if (playerZ >= NSEG * SEGLEN) playerZ -= NSEG * SEGLEN;
}

int main(void) {
    setup_callbacks();

    vram_buf[0] = (unsigned int *)0x44000000;
    vram_buf[1] = (unsigned int *)(0x44000000 + STRIDE * SH * 4);

    sceDisplaySetMode(0, SW, SH);
    sceDisplaySetFrameBuf(vram_buf[0], STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_IMMEDIATE);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    build_track();

    int back = 1;
    while (!exitRequested) {
        update();
        draw_frame(vram_buf[back]);
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(vram_buf[back], STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
        back ^= 1;
    }
    sceKernelExitGame();
    return 0;
}
