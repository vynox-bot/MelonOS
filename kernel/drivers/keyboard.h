#pragma once
#include <stdint.h>

/*
 * keyboard.h — PS/2 keyboard driver (polling, German QWERTZ layout)
 *
 * Covers all printable ASCII characters (0x20–0x7E) that the VGA font supports.
 *
 * Layout notes:
 *  - Y and Z are swapped vs. US QWERTY (QWERTZ).
 *  - Shift+number row produces DE symbols: ! " _ $ % & / ( ) =
 *  - AltGr combinations: @ { [ ] } \ ~ |
 *  - Umlauts (ä ö ü ß) have no glyph in the 8×16 font → produce 0.
 */

/* Special return values for non-printable keys. */
#define KEY_BACKSPACE  '\b'     /* 0x08 — delete character to the left  */
#define KEY_TAB        '\t'     /* 0x09 — horizontal tab                */
#define KEY_ENTER      '\n'     /* 0x0A — submit / newline              */
#define KEY_ESCAPE     0x1B     /* 0x1B — escape                        */

/* Navigation keys (non-printable, low control-code range). */
#define KEY_UP         0x01     /* up arrow                             */
#define KEY_DOWN       0x02     /* down arrow                           */
#define KEY_LEFT       0x03     /* left arrow                           */
#define KEY_RIGHT      0x04     /* right arrow                          */
#define KEY_PGUP       0x0B     /* page up                              */
#define KEY_PGDN       0x0C     /* page down                            */
#define KEY_HOME       0x0E     /* home                                 */
#define KEY_END        0x0F     /* end                                  */
#define KEY_DEL        0x7F     /* forward delete                       */

#define KBD_RAW_EXTENDED  0x100u
#define KBD_RAW_MAX_KEYS  512u

typedef enum {
	KBD_RAW_ESC         = 0x01u,
	KBD_RAW_1           = 0x02u,
	KBD_RAW_2           = 0x03u,
	KBD_RAW_3           = 0x04u,
	KBD_RAW_4           = 0x05u,
	KBD_RAW_5           = 0x06u,
	KBD_RAW_6           = 0x07u,
	KBD_RAW_7           = 0x08u,
	KBD_RAW_8           = 0x09u,
	KBD_RAW_9           = 0x0Au,
	KBD_RAW_0           = 0x0Bu,
	KBD_RAW_BACKSPACE   = 0x0Eu,
	KBD_RAW_TAB         = 0x0Fu,
	KBD_RAW_Q           = 0x10u,
	KBD_RAW_W           = 0x11u,
	KBD_RAW_E           = 0x12u,
	KBD_RAW_R           = 0x13u,
	KBD_RAW_T           = 0x14u,
	KBD_RAW_Z           = 0x15u,
	KBD_RAW_U           = 0x16u,
	KBD_RAW_I           = 0x17u,
	KBD_RAW_O           = 0x18u,
	KBD_RAW_P           = 0x19u,
	KBD_RAW_ENTER       = 0x1Cu,
	KBD_RAW_LEFTCTRL    = 0x1Du,
	KBD_RAW_A           = 0x1Eu,
	KBD_RAW_S           = 0x1Fu,
	KBD_RAW_D           = 0x20u,
	KBD_RAW_F           = 0x21u,
	KBD_RAW_G           = 0x22u,
	KBD_RAW_H           = 0x23u,
	KBD_RAW_J           = 0x24u,
	KBD_RAW_K           = 0x25u,
	KBD_RAW_L           = 0x26u,
	KBD_RAW_LEFTSHIFT   = 0x2Au,
	KBD_RAW_Y           = 0x2Cu,
	KBD_RAW_X           = 0x2Du,
	KBD_RAW_C           = 0x2Eu,
	KBD_RAW_V           = 0x2Fu,
	KBD_RAW_B           = 0x30u,
	KBD_RAW_N           = 0x31u,
	KBD_RAW_M           = 0x32u,
	KBD_RAW_RIGHTSHIFT  = 0x36u,
	KBD_RAW_LEFTALT     = 0x38u,
	KBD_RAW_SPACE       = 0x39u,
	KBD_RAW_CAPSLOCK    = 0x3Au,
	KBD_RAW_F1          = 0x3Bu,
	KBD_RAW_F2          = 0x3Cu,
	KBD_RAW_F3          = 0x3Du,
	KBD_RAW_F4          = 0x3Eu,
	KBD_RAW_F5          = 0x3Fu,
	KBD_RAW_F6          = 0x40u,
	KBD_RAW_F7          = 0x41u,
	KBD_RAW_F8          = 0x42u,
	KBD_RAW_F9          = 0x43u,
	KBD_RAW_F10         = 0x44u,
	KBD_RAW_HOME        = KBD_RAW_EXTENDED | 0x47u,
	KBD_RAW_UP          = KBD_RAW_EXTENDED | 0x48u,
	KBD_RAW_PAGEUP      = KBD_RAW_EXTENDED | 0x49u,
	KBD_RAW_LEFT        = KBD_RAW_EXTENDED | 0x4Bu,
	KBD_RAW_RIGHT       = KBD_RAW_EXTENDED | 0x4Du,
	KBD_RAW_END         = KBD_RAW_EXTENDED | 0x4Fu,
	KBD_RAW_DOWN        = KBD_RAW_EXTENDED | 0x50u,
	KBD_RAW_PAGEDOWN    = KBD_RAW_EXTENDED | 0x51u,
	KBD_RAW_INSERT      = KBD_RAW_EXTENDED | 0x52u,
	KBD_RAW_DELETE      = KBD_RAW_EXTENDED | 0x53u,
	KBD_RAW_RIGHTCTRL   = KBD_RAW_EXTENDED | 0x1Du,
	KBD_RAW_RIGHTALT    = KBD_RAW_EXTENDED | 0x38u,
	KBD_RAW_NUMPAD_ENTER = KBD_RAW_EXTENDED | 0x1Cu,
} keyboard_raw_key_t;

typedef struct {
	uint16_t key;
	uint8_t  pressed;
	char     character;
} keyboard_event_t;

/*
 * One-time init.  Call after mouse_init().  Currently a no-op since the
 * keyboard port is enabled by the 8042 at power-on, but exists for symmetry.
 */
void keyboard_init(void);

/*
 * Process at most one pending PS/2 keyboard byte, updating raw key state,
 * raw press/release events, and the translated character queue.
 * Returns non-zero if a keyboard byte was consumed.
 */
int keyboard_update(void);

/*
 * Pop one translated character from the keyboard character queue.
 *
 * Returns printable ASCII or one of the KEY_* constants above. Returns 0 when
 * no translated key is queued. Raw keyboard bytes are processed by
 * keyboard_update(), which should be called regularly from the main loop.
 */
char keyboard_poll(void);

/* Pop the next raw key event, if any. Returns non-zero on success. */
int keyboard_poll_event(keyboard_event_t *out_event);

/* Query whether a raw key is currently held down. */
int keyboard_is_down(uint16_t key);
