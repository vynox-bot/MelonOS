#include "doomgeneric_shim.h"

#include "doom_compat.h"
#include "heap.h"
#include "keyboard.h"
#include "mouse.h"
#include "timer.h"

#define DG_RESX 640u
#define DG_RESY 400u

/* DoomGeneric-compatible key values from doomkeys.h. */
#define DG_KEY_RIGHTARROW  0xAEu
#define DG_KEY_LEFTARROW   0xACu
#define DG_KEY_UPARROW     0xADu
#define DG_KEY_DOWNARROW   0xAFu
#define DG_KEY_ESCAPE      27u
#define DG_KEY_ENTER       13u
#define DG_KEY_TAB         9u
#define DG_KEY_F1          (0x80u + 0x3Bu)
#define DG_KEY_F2          (0x80u + 0x3Cu)
#define DG_KEY_F3          (0x80u + 0x3Du)
#define DG_KEY_F4          (0x80u + 0x3Eu)
#define DG_KEY_F5          (0x80u + 0x3Fu)
#define DG_KEY_F6          (0x80u + 0x40u)
#define DG_KEY_F7          (0x80u + 0x41u)
#define DG_KEY_F8          (0x80u + 0x42u)
#define DG_KEY_F9          (0x80u + 0x43u)
#define DG_KEY_F10         (0x80u + 0x44u)
#define DG_KEY_BACKSPACE   0x7Fu
#define DG_KEY_EQUALS      0x3Du
#define DG_KEY_MINUS       0x2Du
#define DG_KEY_RSHIFT      (0x80u + 0x36u)
#define DG_KEY_RCTRL       (0x80u + 0x1Du)
#define DG_KEY_RALT        (0x80u + 0x38u)
#define DG_KEY_CAPSLOCK    (0x80u + 0x3Au)
#define DG_KEY_HOME        (0x80u + 0x47u)
#define DG_KEY_END         (0x80u + 0x4Fu)
#define DG_KEY_PGUP        (0x80u + 0x49u)
#define DG_KEY_PGDN        (0x80u + 0x51u)
#define DG_KEY_INS         (0x80u + 0x52u)
#define DG_KEY_DEL         (0x80u + 0x53u)

#define DG_QUEUE_LEN  64u

typedef struct {
    int pressed;
    unsigned char key;
} dg_key_event_t;

static dg_key_event_t s_queue[DG_QUEUE_LEN];
static uint8_t s_head = 0;
static uint8_t s_tail = 0;
static uint8_t s_count = 0;
static unsigned char s_last_key = 0;
static uint8_t s_last_pressed = 0;
static uint8_t s_capture_input = 0;
static uint8_t s_started = 0;
static uint32_t s_frame_counter = 0;
static uint32_t *s_framebuffer = (uint32_t *)0;
static char s_title[48] = "Doom";

/* Error signalling: set by doomgeneric_shim_signal_error(), polled by
 * doomgeneric_shim_run_frame() and doom.c to stop the engine gracefully. */
static volatile int s_doom_fatal = 0;
static char s_doom_error_msg[256] = "";

#ifdef MELONOS_DOOM_ENGINE_LINKED
extern uint32_t *DG_ScreenBuffer;
#endif

static void doomgeneric_Create_missing(int argc, char **argv)
{
    (void)argc;
    (void)argv;
}

static void doomgeneric_Tick_missing(void)
{
}

void doomgeneric_Create(int argc, char **argv)
    __attribute__((weak, alias("doomgeneric_Create_missing")));
void doomgeneric_Tick(void)
    __attribute__((weak, alias("doomgeneric_Tick_missing")));

static void dg_copy(char *dst, const char *src, int maxlen)
{
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void clear_queue(void)
{
    s_head = 0;
    s_tail = 0;
    s_count = 0;
}

#ifdef MELONOS_DOOM_ENGINE_LINKED
static uint32_t *ensure_framebuffer(void)
{
    if (!s_framebuffer)
        s_framebuffer = (uint32_t *)malloc(DG_RESX * DG_RESY * sizeof(uint32_t));
    return s_framebuffer;
}
#endif

static void queue_event(int pressed, unsigned char key)
{
    if (s_count >= DG_QUEUE_LEN)
        return;

    s_queue[s_tail].pressed = pressed;
    s_queue[s_tail].key = key;
    s_tail = (uint8_t)((s_tail + 1u) % DG_QUEUE_LEN);
    s_count++;
    s_last_pressed = (uint8_t)pressed;
    s_last_key = key;
}

static unsigned char uppercase_ascii(unsigned char ch)
{
    if (ch >= 'a' && ch <= 'z')
        return (unsigned char)(ch - 'a' + 'A');
    return ch;
}

static int map_raw_key(uint16_t raw_key, char translated, unsigned char *out_key)
{
    switch (raw_key) {
    case KBD_RAW_UP:           *out_key = DG_KEY_UPARROW; return 1;
    case KBD_RAW_DOWN:         *out_key = DG_KEY_DOWNARROW; return 1;
    case KBD_RAW_LEFT:         *out_key = DG_KEY_LEFTARROW; return 1;
    case KBD_RAW_RIGHT:        *out_key = DG_KEY_RIGHTARROW; return 1;
    case KBD_RAW_HOME:         *out_key = DG_KEY_HOME; return 1;
    case KBD_RAW_END:          *out_key = DG_KEY_END; return 1;
    case KBD_RAW_PAGEUP:       *out_key = DG_KEY_PGUP; return 1;
    case KBD_RAW_PAGEDOWN:     *out_key = DG_KEY_PGDN; return 1;
    case KBD_RAW_INSERT:       *out_key = DG_KEY_INS; return 1;
    case KBD_RAW_DELETE:       *out_key = DG_KEY_DEL; return 1;
    case KBD_RAW_ENTER:
    case KBD_RAW_NUMPAD_ENTER: *out_key = DG_KEY_ENTER; return 1;
    case KBD_RAW_TAB:          *out_key = DG_KEY_TAB; return 1;
    case KBD_RAW_ESC:          *out_key = DG_KEY_ESCAPE; return 1;
    case KBD_RAW_BACKSPACE:    *out_key = DG_KEY_BACKSPACE; return 1;
    case KBD_RAW_LEFTSHIFT:
    case KBD_RAW_RIGHTSHIFT:   *out_key = DG_KEY_RSHIFT; return 1;
    case KBD_RAW_LEFTCTRL:
    case KBD_RAW_RIGHTCTRL:    *out_key = DG_KEY_RCTRL; return 1;
    case KBD_RAW_LEFTALT:
    case KBD_RAW_RIGHTALT:     *out_key = DG_KEY_RALT; return 1;
    case KBD_RAW_CAPSLOCK:     *out_key = DG_KEY_CAPSLOCK; return 1;
    case KBD_RAW_F1:           *out_key = DG_KEY_F1; return 1;
    case KBD_RAW_F2:           *out_key = DG_KEY_F2; return 1;
    case KBD_RAW_F3:           *out_key = DG_KEY_F3; return 1;
    case KBD_RAW_F4:           *out_key = DG_KEY_F4; return 1;
    case KBD_RAW_F5:           *out_key = DG_KEY_F5; return 1;
    case KBD_RAW_F6:           *out_key = DG_KEY_F6; return 1;
    case KBD_RAW_F7:           *out_key = DG_KEY_F7; return 1;
    case KBD_RAW_F8:           *out_key = DG_KEY_F8; return 1;
    case KBD_RAW_F9:           *out_key = DG_KEY_F9; return 1;
    case KBD_RAW_F10:          *out_key = DG_KEY_F10; return 1;
    default:
        break;
    }

    if (!translated)
        return 0;

    if (translated == KEY_ENTER)      *out_key = DG_KEY_ENTER;
    else if (translated == KEY_TAB)   *out_key = DG_KEY_TAB;
    else if (translated == KEY_ESCAPE)*out_key = DG_KEY_ESCAPE;
    else if (translated == KEY_BACKSPACE) *out_key = DG_KEY_BACKSPACE;
    else {
        unsigned char ascii = uppercase_ascii((unsigned char)translated);
        if (ascii >= 0x20u && ascii <= 0x7Eu) {
            *out_key = ascii;
        } else {
            return 0;
        }
    }
    return 1;
}

void doomgeneric_shim_tick(void)
{
    keyboard_event_t event;

    if (!s_capture_input) {
        while (keyboard_poll_event(&event)) {
        }
        clear_queue();
        return;
    }

    while (keyboard_poll_event(&event)) {
        unsigned char doom_key = 0;
        if (map_raw_key(event.key, event.character, &doom_key))
            queue_event(event.pressed != 0, doom_key);
    }
}

/* Abort context: I_Error calls doomgeneric_shim_abort() which longjmps here. */
static jmp_buf          g_doom_abort_buf;
static volatile int     g_doom_abort_armed = 0;

int doomgeneric_shim_start(const char *iwad_path)
{
    static char s_iwad_path[96];
    static char *argv[3];
    int argc = 1;

    if (!doomgeneric_shim_engine_linked())
        return 0;
    if (s_started)
        return 1;

    argv[0] = "doom";
    if (iwad_path && *iwad_path) {
        dg_copy(s_iwad_path, iwad_path, (int)sizeof(s_iwad_path));
        argv[1] = "-iwad";
        argv[2] = s_iwad_path;
        argc = 3;
    }

    /* Arm the abort context so I_Error can longjmp back here instead of
     * returning from a noreturn function and crashing the OS. */
    if (setjmp(g_doom_abort_buf) != 0) {
        /* longjmp from doomgeneric_shim_abort() landed here — engine hit I_Error */
        g_doom_abort_armed = 0;
        s_capture_input = 0;
        return 0;
    }
    g_doom_abort_armed = 1;
    doomgeneric_Create(argc, argv);
    g_doom_abort_armed = 0;
    s_started = 1;
    return 1;
}

int doomgeneric_shim_started(void)
{
    return s_started != 0;
}

void doomgeneric_shim_run_frame(void)
{
    if (!doomgeneric_shim_engine_linked() || !s_started || s_doom_fatal)
        return;

    doomgeneric_Tick();
}

void doomgeneric_shim_set_capture_input(int enabled)
{
    s_capture_input = enabled != 0;
    if (!s_capture_input)
        clear_queue();
}

int doomgeneric_shim_capture_input(void)
{
    return s_capture_input != 0;
}

int doomgeneric_shim_engine_linked(void)
{
    return doomgeneric_Create != doomgeneric_Create_missing
        && doomgeneric_Tick != doomgeneric_Tick_missing;
}

void doomgeneric_shim_abort(void)
{
    if (g_doom_abort_armed) {
        g_doom_abort_armed = 0;
        longjmp(g_doom_abort_buf, 1);
    }
    /* Not armed: I_Error was called outside of doomgeneric_Create.
     * Spin so we at least don't return into caller-generated noreturn UB. */
    for (;;) {}
}

void doomgeneric_shim_signal_error(const char *msg)
{
    if (!s_doom_fatal) {
        int i = 0;
        while (msg && msg[i] && i < (int)sizeof(s_doom_error_msg) - 1) {
            s_doom_error_msg[i] = msg[i];
            i++;
        }
        s_doom_error_msg[i] = '\0';
        s_doom_fatal = 1;
    }
}

int doomgeneric_shim_has_error(void)
{
    return s_doom_fatal != 0;
}

const char *doomgeneric_shim_error_msg(void)
{
    return s_doom_error_msg;
}

void doomgeneric_shim_get_title(char *out, int maxlen)
{
    if (!out || maxlen <= 0)
        return;

    dg_copy(out, s_title, maxlen);
}

const uint32_t *doomgeneric_shim_framebuffer(uint32_t *width_out,
                                             uint32_t *height_out)
{
    if (width_out)
        *width_out = DG_RESX;
    if (height_out)
        *height_out = DG_RESY;
    return s_framebuffer;
}

uint32_t doomgeneric_shim_frame_counter(void)
{
    return s_frame_counter;
}

uint32_t doomgeneric_shim_queue_depth(void)
{
    return s_count;
}

unsigned char doomgeneric_shim_last_key(void)
{
    return s_last_key;
}

int doomgeneric_shim_last_pressed(void)
{
    return s_last_pressed != 0;
}

void doomgeneric_shim_key_name(unsigned char key, char *out, int maxlen)
{
    if (!out || maxlen <= 0)
        return;

    switch (key) {
    case 0:                 dg_copy(out, "None", maxlen); break;
    case DG_KEY_UPARROW:    dg_copy(out, "UP", maxlen); break;
    case DG_KEY_DOWNARROW:  dg_copy(out, "DOWN", maxlen); break;
    case DG_KEY_LEFTARROW:  dg_copy(out, "LEFT", maxlen); break;
    case DG_KEY_RIGHTARROW: dg_copy(out, "RIGHT", maxlen); break;
    case DG_KEY_ESCAPE:     dg_copy(out, "ESC", maxlen); break;
    case DG_KEY_ENTER:      dg_copy(out, "ENTER", maxlen); break;
    case DG_KEY_TAB:        dg_copy(out, "TAB", maxlen); break;
    case DG_KEY_BACKSPACE:  dg_copy(out, "BACKSPACE", maxlen); break;
    case DG_KEY_RSHIFT:     dg_copy(out, "SHIFT", maxlen); break;
    case DG_KEY_RCTRL:      dg_copy(out, "CTRL", maxlen); break;
    case DG_KEY_RALT:       dg_copy(out, "ALT", maxlen); break;
    case DG_KEY_HOME:       dg_copy(out, "HOME", maxlen); break;
    case DG_KEY_END:        dg_copy(out, "END", maxlen); break;
    case DG_KEY_PGUP:       dg_copy(out, "PGUP", maxlen); break;
    case DG_KEY_PGDN:       dg_copy(out, "PGDN", maxlen); break;
    case DG_KEY_INS:        dg_copy(out, "INS", maxlen); break;
    case DG_KEY_DEL:        dg_copy(out, "DEL", maxlen); break;
    default:
        if (key >= 0x20u && key <= 0x7Eu) {
            out[0] = (char)key;
            out[1] = '\0';
        } else {
            dg_copy(out, "KEY", maxlen);
        }
        break;
    }
}

/* DoomGeneric platform callbacks. */
void DG_Init(void)
{
    dg_copy(s_title, "Doom", (int)sizeof(s_title));
}

void DG_DrawFrame(void)
{
#ifdef MELONOS_DOOM_ENGINE_LINKED
    uint32_t *dst = ensure_framebuffer();
    uint32_t *src = DG_ScreenBuffer;
    uint32_t count = DG_RESX * DG_RESY;

    if (!dst || !src)
        return;

    for (uint32_t i = 0; i < count; i++)
        dst[i] = src[i];

    s_frame_counter++;
#endif
}

void DG_SleepMs(uint32_t ms)
{
    uint64_t until = timer_millis() + (uint64_t)ms;
    while (timer_millis() < until) {
        timer_update();
    }
}

uint32_t DG_GetTicksMs(void)
{
    return (uint32_t)timer_millis();
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    if (!pressed || !key || !s_count)
        return 0;

    *pressed = s_queue[s_head].pressed;
    *key = s_queue[s_head].key;
    s_head = (uint8_t)((s_head + 1u) % DG_QUEUE_LEN);
    s_count--;
    return 1;
}

void DG_SetWindowTitle(const char *title)
{
    if (!title || !*title) {
        dg_copy(s_title, "Doom", (int)sizeof(s_title));
        return;
    }

    dg_copy(s_title, title, (int)sizeof(s_title));
}