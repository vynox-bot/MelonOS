#pragma once
#include <stdint.h>

#define MOUSE_BTN_LEFT   0x01
#define MOUSE_BTN_RIGHT  0x02
#define MOUSE_BTN_MIDDLE 0x04

typedef struct {
    int16_t  dx;        /* signed horizontal delta  */
    int16_t  dy;        /* signed vertical delta (PS/2 upward = positive) */
    uint8_t  buttons;   /* bitmask MOUSE_BTN_* */
    int8_t   scroll;    /* Z-axis: <0 = wheel up, >0 = wheel down (IntelliMouse) */
} mouse_packet_t;

/* Initialise the PS/2 aux (mouse) device via the 8042 controller. */
void mouse_init(void);

/*
 * Non-blocking poll.  Returns 1 and fills *out when a complete 3-byte packet
 * has been assembled; returns 0 otherwise.  Call from the main loop.
 */
int  mouse_poll(mouse_packet_t *out);
