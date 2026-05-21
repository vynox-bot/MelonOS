#include "keyboard.h"
#include "port.h"

/* ── 8042 controller ports ───────────────────────────────────────────────── */
#define KBD_STATUS  0x64
#define KBD_DATA    0x60
#define ST_OBF      0x01    /* output buffer full (data ready)  */
#define ST_AUX      0x20    /* data originated from mouse (aux) */

/* ── Driver state ────────────────────────────────────────────────────────── */
#define KBD_CHAR_QUEUE_LEN   32
#define KBD_EVENT_QUEUE_LEN  64

static uint8_t          s_key_down[KBD_RAW_MAX_KEYS];
static char             s_char_queue[KBD_CHAR_QUEUE_LEN];
static uint8_t          s_char_head = 0;
static uint8_t          s_char_tail = 0;
static uint8_t          s_char_count = 0;
static keyboard_event_t s_event_queue[KBD_EVENT_QUEUE_LEN];
static uint8_t          s_event_head = 0;
static uint8_t          s_event_tail = 0;
static uint8_t          s_event_count = 0;
static uint8_t          s_e0 = 0;

/* ══════════════════════════════════════════════════════════════════════════
 * German QWERTZ, scancode set 1 — make codes 0x00–0x7F.
 *
 * Array value = ASCII char to produce (0 = nothing / no glyph).
 * Special keys encoded directly as KEY_* constants (numeric values ≤ 0x1B).
 * ══════════════════════════════════════════════════════════════════════════ */

/* Unshifted */
static const uint8_t s_normal[128] = {
    /* Key        sc    DE unshifted */
    [0x01]  = KEY_ESCAPE,
    [0x02]  = '1',
    [0x03]  = '2',
    [0x04]  = '3',
    [0x05]  = '4',
    [0x06]  = '5',
    [0x07]  = '6',
    [0x08]  = '7',
    [0x09]  = '8',
    [0x0A]  = '9',
    [0x0B]  = '0',
    /* 0x0C ß — no ASCII glyph in the 8×16 font → 0          */
    /* 0x0D ´  — acute dead key                  → 0          */
    [0x0E]  = KEY_BACKSPACE,
    [0x0F]  = KEY_TAB,
    [0x10]  = 'q',
    [0x11]  = 'w',
    [0x12]  = 'e',
    [0x13]  = 'r',
    [0x14]  = 't',
    [0x15]  = 'z',  /* DE: Z key at the US‑Y physical position */
    [0x16]  = 'u',
    [0x17]  = 'i',
    [0x18]  = 'o',
    [0x19]  = 'p',
    /* 0x1A ü — no ASCII glyph → 0                            */
    [0x1B]  = '+',
    [0x1C]  = KEY_ENTER,
    /* 0x1D LCtrl                                              */
    [0x1E]  = 'a',
    [0x1F]  = 's',
    [0x20]  = 'd',
    [0x21]  = 'f',
    [0x22]  = 'g',
    [0x23]  = 'h',
    [0x24]  = 'j',
    [0x25]  = 'k',
    [0x26]  = 'l',
    /* 0x27 ö — no ASCII glyph → 0                            */
    /* 0x28 ä — no ASCII glyph → 0                            */
    [0x29]  = '^',  /* key left of 1 */
    /* 0x2A LShift                                             */
    [0x2B]  = '#',
    [0x2C]  = 'y',  /* DE: Y key at the US‑Z physical position */
    [0x2D]  = 'x',
    [0x2E]  = 'c',
    [0x2F]  = 'v',
    [0x30]  = 'b',
    [0x31]  = 'n',
    [0x32]  = 'm',
    [0x33]  = ',',
    [0x34]  = '.',
    [0x35]  = '-',
    /* 0x36 RShift                                             */
    [0x37]  = '*',  /* numpad * */
    /* 0x38 LAlt                                               */
    [0x39]  = ' ',
    [0x56]  = '<',  /* DE extra ISO key between LShift and Y   */
};

/* Shifted */
static const uint8_t s_shifted[128] = {
    [0x01]  = KEY_ESCAPE,
    [0x02]  = '!',
    [0x03]  = '"',  /* DE: Shift+2 = "                         */
    /* 0x04 Shift+3 = § — no ASCII glyph → 0                  */
    [0x05]  = '$',
    [0x06]  = '%',
    [0x07]  = '&',
    [0x08]  = '/',  /* DE: Shift+7 = /                         */
    [0x09]  = '(',  /* DE: Shift+8 = (                         */
    [0x0A]  = ')',  /* DE: Shift+9 = )                         */
    [0x0B]  = '=',  /* DE: Shift+0 = =                         */
    [0x0C]  = '?',  /* DE: Shift+ß = ?                         */
    [0x0D]  = '`',  /* Shift+´ = grave (ASCII 0x60)            */
    [0x0E]  = KEY_BACKSPACE,
    [0x0F]  = KEY_TAB,
    [0x10]  = 'Q',
    [0x11]  = 'W',
    [0x12]  = 'E',
    [0x13]  = 'R',
    [0x14]  = 'T',
    [0x15]  = 'Z',
    [0x16]  = 'U',
    [0x17]  = 'I',
    [0x18]  = 'O',
    [0x19]  = 'P',
    /* 0x1A Shift+ü = Ü — no ASCII glyph → 0                  */
    [0x1B]  = '*',  /* DE: Shift++ = *                         */
    [0x1C]  = KEY_ENTER,
    [0x1E]  = 'A',
    [0x1F]  = 'S',
    [0x20]  = 'D',
    [0x21]  = 'F',
    [0x22]  = 'G',
    [0x23]  = 'H',
    [0x24]  = 'J',
    [0x25]  = 'K',
    [0x26]  = 'L',
    /* 0x27 Shift+ö = Ö — no ASCII glyph → 0                  */
    /* 0x28 Shift+ä = Ä — no ASCII glyph → 0                  */
    /* 0x29 Shift+^ = °  — no ASCII glyph → 0                 */
    [0x2B]  = '\'', /* DE: Shift+# = '                         */
    [0x2C]  = 'Y',
    [0x2D]  = 'X',
    [0x2E]  = 'C',
    [0x2F]  = 'V',
    [0x30]  = 'B',
    [0x31]  = 'N',
    [0x32]  = 'M',
    [0x33]  = ';',  /* DE: Shift+, = ;                         */
    [0x34]  = ':',  /* DE: Shift+. = :                         */
    [0x35]  = '_',  /* DE: Shift+- = _                         */
    [0x37]  = '*',
    [0x39]  = ' ',
    [0x56]  = '>',  /* Shift+< = >                             */
};

/* AltGr (right Alt / E0 0x38) — printable ASCII only        */
static const uint8_t s_altgr_map[128] = {
    [0x08]  = '{',  /* AltGr+7  */
    [0x09]  = '[',  /* AltGr+8  */
    [0x0A]  = ']',  /* AltGr+9  */
    [0x0B]  = '}',  /* AltGr+0  */
    [0x0C]  = '\\', /* AltGr+ß  */
    [0x10]  = '@',  /* AltGr+Q  */
    [0x1B]  = '~',  /* AltGr++  */
    [0x56]  = '|',  /* AltGr+<  */
};

/* ── Public API ──────────────────────────────────────────────────────────── */

static int keyboard_shift_down(void)
{
    return s_key_down[KBD_RAW_LEFTSHIFT] || s_key_down[KBD_RAW_RIGHTSHIFT];
}

static int keyboard_altgr_down(void)
{
    return s_key_down[KBD_RAW_RIGHTALT];
}

static void queue_char(char c)
{
    if (!c || s_char_count >= KBD_CHAR_QUEUE_LEN)
        return;

    s_char_queue[s_char_tail] = c;
    s_char_tail = (uint8_t)((s_char_tail + 1) % KBD_CHAR_QUEUE_LEN);
    s_char_count++;
}

static void queue_event(uint16_t key, uint8_t pressed, char character)
{
    if (s_event_count >= KBD_EVENT_QUEUE_LEN)
        return;

    s_event_queue[s_event_tail].key = key;
    s_event_queue[s_event_tail].pressed = pressed;
    s_event_queue[s_event_tail].character = character;
    s_event_tail = (uint8_t)((s_event_tail + 1) % KBD_EVENT_QUEUE_LEN);
    s_event_count++;
}

static char translate_scancode(uint8_t base)
{
    if (base >= 128)
        return 0;

    if (keyboard_altgr_down())
        return (char)s_altgr_map[base];
    if (keyboard_shift_down())
        return (char)s_shifted[base];
    return (char)s_normal[base];
}

void keyboard_init(void)
{
    /* Keyboard is enabled by default at 8042 power-on — nothing to do. */
    for (uint32_t i = 0; i < KBD_RAW_MAX_KEYS; i++)
        s_key_down[i] = 0;
    s_char_head = s_char_tail = s_char_count = 0;
    s_event_head = s_event_tail = s_event_count = 0;
    s_e0 = 0;
}

int keyboard_update(void)
{
    uint8_t st = inb(KBD_STATUS);

    if (!(st & ST_OBF))
        return 0;

    if (st & ST_AUX)
        return 0;

    uint8_t sc = inb(KBD_DATA);

    if (sc == 0xE0) {
        s_e0 = 1;
        return 1;
    }

    int e0 = s_e0;
    s_e0 = 0;

    uint8_t is_break = sc & 0x80;
    uint8_t base     = sc & 0x7F;
    uint16_t raw_key = (uint16_t)(e0 ? (KBD_RAW_EXTENDED | base) : base);

    if (raw_key < KBD_RAW_MAX_KEYS)
        s_key_down[raw_key] = (uint8_t)!is_break;

    char character = 0;
    if (!is_break) {
        if (e0) {
            switch (base) {
                case 0x1C: character = KEY_ENTER; break;
                case 0x48: character = KEY_UP;    break;
                case 0x50: character = KEY_DOWN;  break;
                case 0x4B: character = KEY_LEFT;  break;
                case 0x4D: character = KEY_RIGHT; break;
                case 0x49: character = KEY_PGUP;  break;
                case 0x51: character = KEY_PGDN;  break;
                case 0x47: character = KEY_HOME;  break;
                case 0x4F: character = KEY_END;   break;
                case 0x53: character = KEY_DEL;   break;
                default:   break;
            }
        } else {
            character = translate_scancode(base);
        }
        if (character)
            queue_char(character);
    }

    queue_event(raw_key, (uint8_t)!is_break, character);
    return 1;
}

char keyboard_poll(void)
{
    if (!s_char_count)
        return 0;

    char c = s_char_queue[s_char_head];
    s_char_head = (uint8_t)((s_char_head + 1) % KBD_CHAR_QUEUE_LEN);
    s_char_count--;
    return c;
}

int keyboard_poll_event(keyboard_event_t *out_event)
{
    if (!out_event || !s_event_count)
        return 0;

    *out_event = s_event_queue[s_event_head];
    s_event_head = (uint8_t)((s_event_head + 1) % KBD_EVENT_QUEUE_LEN);
    s_event_count--;
    return 1;
}

int keyboard_is_down(uint16_t key)
{
    if (key >= KBD_RAW_MAX_KEYS)
        return 0;
    return s_key_down[key] != 0;
}
