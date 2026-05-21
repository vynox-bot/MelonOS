#include "mouse.h"
#include "port.h"

/* ── 8042 / PS/2 controller ─────────────────────────────────────────────── */
#define KBD_STATUS  0x64    /* r: status register            */
#define KBD_CMD     0x64    /* w: command register           */
#define KBD_DATA    0x60    /* r/w: data port                */

#define STATUS_OUT_FULL  0x01   /* bit 0: output buffer has data       */
#define STATUS_IN_FULL   0x02   /* bit 1: input buffer full (busy)     */
#define STATUS_MOUSE_OUT 0x20   /* bit 5: output data came from mouse  */

/* Wait until input buffer (controller-side) is empty before writing. */
static void wait_write(void)
{
    uint32_t t = 100000;
    while (t-- && (inb(KBD_STATUS) & STATUS_IN_FULL))
        io_wait();
}

/*
 * Read exactly one byte that originated from the MOUSE (bit 5 set).
 * Any keyboard bytes that arrive in the meantime are discarded.
 * Returns 0 on timeout (so init never hangs if mouse is absent).
 */
static uint8_t read_mouse(void)
{
    for (uint32_t t = 200000; t; t--) {
        uint8_t s = inb(KBD_STATUS);
        if (s & STATUS_OUT_FULL) {
            uint8_t d = inb(KBD_DATA);
            if (s & STATUS_MOUSE_OUT)
                return d;       /* genuine mouse byte — return it */
            /* keyboard byte slipped in — discard and keep waiting */
        }
        io_wait();
    }
    return 0;   /* timeout */
}

/* Drain ALL pending bytes from the output buffer (keyboard + mouse). */
static void flush(void)
{
    for (int i = 0; i < 32; i++) {
        if (!(inb(KBD_STATUS) & STATUS_OUT_FULL)) break;
        (void)inb(KBD_DATA);
        io_wait();
    }
}

/* Send a byte directly to the mouse via the 8042's write-to-aux command. */
static void mouse_write(uint8_t byte)
{
    wait_write();
    outb(KBD_CMD, 0xD4);
    wait_write();
    outb(KBD_DATA, byte);
}

/*
 * Send one command byte to the mouse and consume the ACK (0xFA).
 * Uses read_mouse() so stray keyboard bytes never corrupt the ACK.
 */
static void mouse_cmd(uint8_t byte)
{
    mouse_write(byte);
    read_mouse();   /* discard ACK */
}

/* ── Packet assembly state machine ──────────────────────────────────────── */
static uint8_t  s_buf[4];
static uint8_t  s_idx = 0;
static uint8_t  s_pkt_len = 3;   /* 3 for standard PS/2, 4 for IntelliMouse */

/* ── Public API ──────────────────────────────────────────────────────────── */

void mouse_init(void)
{
    flush();

    /* 1. Enable auxiliary device */
    wait_write(); outb(KBD_CMD, 0xA8);
    io_wait();    flush();

    /* 2. Write a known-good Controller Command Byte directly.
     *    Reading it back via read_mouse() is wrong — the CCB response comes
     *    from the keyboard path (bit5=0), so read_mouse() (which requires
     *    bit5=1) times out returning 0, and writing 0x02 disables the
     *    Set2→Set1 keyboard translation bit, causing wrong scancodes.
     *    0x44 = bit6 (translation ON) | bit2 (system flag).
     */
    wait_write(); outb(KBD_CMD, 0x60);
    wait_write(); outb(KBD_DATA, 0x44);

    /* 3. Reset mouse — gets it into a clean known state */
    mouse_cmd(0xFF);
    read_mouse();   /* self-test result (0xAA) */
    read_mouse();   /* device ID (0x00) */
    flush();

    /* 4. Set defaults (100 samples/sec, 4 cnt/mm, 1:1 scaling) */
    mouse_cmd(0xF6);

    /* 5. Try to enable IntelliMouse Z-axis (scroll wheel).
     *    Magic sequence: set sample rate 200, 100, 80, then read device ID.
     *    If the ID comes back as 0x03 the mouse supports 4-byte packets. */
    mouse_cmd(0xF3); mouse_cmd(200);
    mouse_cmd(0xF3); mouse_cmd(100);
    mouse_cmd(0xF3); mouse_cmd(80);
    mouse_write(0xF2);           /* GET DEVICE ID command */
    read_mouse();                /* ACK */
    uint8_t dev_id = read_mouse();
    s_pkt_len = (dev_id == 0x03) ? 4 : 3;

    /* 6. Set sample rate 40 samples/sec — lower rate means the 8042
     *    output buffer empties faster, reducing latency on slow reads.  */
    mouse_cmd(0xF3);
    mouse_cmd(0x28);   /* 40 samples/sec */

    /* 7. Enable data streaming */
    mouse_cmd(0xF4);

    flush();
    s_idx = 0;
}

int mouse_poll(mouse_packet_t *out)
{
    uint8_t status = inb(KBD_STATUS);

    /* Nothing in the output buffer at all */
    if (!(status & STATUS_OUT_FULL))
        return 0;

    /* Data is from the keyboard — leave it for keyboard_poll(), do not consume */
    if (!(status & STATUS_MOUSE_OUT))
        return 0;

    uint8_t byte = inb(KBD_DATA);

    /* Sync: first byte of a packet must have bit 3 set.
     * If we're out of sync, reset and treat this byte as the start. */
    if (s_idx == 0 && !(byte & 0x08))
        return 0;   /* wait for a valid first byte */

    s_buf[s_idx++] = byte;

    if (s_idx < s_pkt_len)
        return 0;

    /* Complete packet */
    s_idx = 0;

    /* Discard overflow packets — motion was too fast (hardware saturated). */
    if (s_buf[0] & 0xC0)
        return 0;

    /* Sign-extend 9-bit dx / dy using the sign bits in byte 0. */
    int16_t dx = (int16_t)s_buf[1];
    int16_t dy = (int16_t)s_buf[2];
    if (s_buf[0] & 0x10) dx |= (int16_t)0xFF00;
    if (s_buf[0] & 0x20) dy |= (int16_t)0xFF00;

    out->dx      = dx;
    out->dy      = dy;
    out->buttons = s_buf[0] & 0x07;
    /* Scroll wheel: byte 3 bits[3:0] = signed 4-bit Z-axis (IntelliMouse) */
    if (s_pkt_len == 4) {
        uint8_t z4 = s_buf[3] & 0x0F;
        out->scroll = (z4 & 0x08) ? (int8_t)(z4 | 0xF0) : (int8_t)z4;
    } else {
        out->scroll = 0;
    }
    return 1;
}
