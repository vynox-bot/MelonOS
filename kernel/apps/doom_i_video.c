#include <stddef.h>
#include <stdint.h>

#include "doomgeneric.h"
#include "i_video.h"

void *malloc(size_t size);
void free(void *ptr);
void *memset(void *dest, int value, size_t len);
void *memcpy(void *dest, const void *src, size_t len);

char *video_driver = (char *)0;
boolean screenvisible = true;
boolean screensaver_mode = false;
float mouse_acceleration = 2.0f;
int mouse_threshold = 10;
int usegamma = 0;
byte *I_VideoBuffer = (byte *)0;
int screen_width = DOOMGENERIC_RESX;
int screen_height = DOOMGENERIC_RESY;
int screen_bpp = 32;
int fullscreen = 0;
int aspect_ratio_correct = 0;
int show_diskicon = 0;
int diskicon_readbytes = 0;
int usemouse = 0;

static struct color s_palette[256];
static grabmouse_callback_t s_grab_callback = (grabmouse_callback_t)0;

extern void I_GetEvent(void);
extern void I_InitInput(void);

static void scale_and_present(void)
{
    int out_w = DOOMGENERIC_RESX;
    int out_h = DOOMGENERIC_RESY;

    if (!I_VideoBuffer || !DG_ScreenBuffer)
        return;

    for (int y = 0; y < out_h; y++) {
        int src_y = (y * SCREENHEIGHT) / out_h;
        for (int x = 0; x < out_w; x++) {
            int src_x = (x * SCREENWIDTH) / out_w;
            byte idx = I_VideoBuffer[src_y * SCREENWIDTH + src_x];
            struct color c = s_palette[idx];
            DG_ScreenBuffer[y * out_w + x] = ((uint32_t)c.r << 16)
                                           | ((uint32_t)c.g << 8)
                                           | (uint32_t)c.b;
        }
    }
}

void I_InitGraphics(void)
{
    if (!I_VideoBuffer)
        I_VideoBuffer = (byte *)malloc(SCREENWIDTH * SCREENHEIGHT);
    if (I_VideoBuffer)
        memset(I_VideoBuffer, 0, SCREENWIDTH * SCREENHEIGHT);
    screenvisible = true;
    I_InitInput();
}

void I_GraphicsCheckCommandLine(void)
{
}

void I_ShutdownGraphics(void)
{
    free(I_VideoBuffer);
    I_VideoBuffer = (byte *)0;
}

void I_SetPalette(byte *palette)
{
    for (int i = 0; i < 256; i++) {
        s_palette[i].r = palette[i * 3 + 0];
        s_palette[i].g = palette[i * 3 + 1];
        s_palette[i].b = palette[i * 3 + 2];
        s_palette[i].a = 0;
    }
}

int I_GetPaletteIndex(int r, int g, int b)
{
    int best = 0;
    uint32_t best_dist = 0xffffffffu;
    for (int i = 0; i < 256; i++) {
        int dr = r - (int)s_palette[i].r;
        int dg = g - (int)s_palette[i].g;
        int db = b - (int)s_palette[i].b;
        uint32_t dist = (uint32_t)(dr * dr + dg * dg + db * db);
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return best;
}

void I_UpdateNoBlit(void)
{
}

void I_FinishUpdate(void)
{
    scale_and_present();
    DG_DrawFrame();
}

void I_ReadScreen(byte *scr)
{
    if (I_VideoBuffer && scr)
        memcpy(scr, I_VideoBuffer, SCREENWIDTH * SCREENHEIGHT);
}

void I_BeginRead(void)
{
}

void I_SetWindowTitle(char *title)
{
    DG_SetWindowTitle(title);
}

void I_CheckIsScreensaver(void)
{
    screensaver_mode = false;
}

void I_SetGrabMouseCallback(grabmouse_callback_t func)
{
    s_grab_callback = func;
    (void)s_grab_callback;
}

void I_DisplayFPSDots(boolean dots_on)
{
    (void)dots_on;
}

void I_BindVideoVariables(void)
{
}

void I_InitWindowTitle(void)
{
}

void I_InitWindowIcon(void)
{
}

void I_StartFrame(void)
{
}

void I_StartTic(void)
{
    I_GetEvent();
}

void I_EnableLoadingDisk(void)
{
}

void I_EndRead(void)
{
}