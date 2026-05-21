#include "bsod.h"
#include "fb.h"
#include "font.h"
#include "pmm.h"
#include <stdint.h>

/* ── COM1 serial port helper (QEMU: run with -serial stdio) ─────────────── */
static inline uint8_t inb_port(uint16_t port)
{
    uint8_t v;
    __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outb_port(uint16_t port, uint8_t val)
{
    __asm__ volatile ("outb %0, %1" :: "a"(val), "Nd"(port));
}

static inline void serial_putc(char c)
{
    /* Poll Transmitter Holding Register Empty (bit 5 of LSR at 0x3FD). */
    while (!(inb_port(0x3FDu) & 0x20u)) {}
    outb_port(0x3F8u, (uint8_t)c);
}

static void serial_puts(const char *s)
{
    while (*s) serial_putc(*s++);
}

static void serial_hex64(uint64_t v)
{
    static const char hx[] = "0123456789ABCDEF";
    for (int i = 60; i >= 0; i -= 4)
        serial_putc(hx[(v >> i) & 0xFu]);
}

/* ── Palette ─────────────────────────────────────────────────────────────── */
#define BSOD_BG     RGB(0x08, 0x00, 0x18)   /* deep purple-black           */
#define BSOD_FG     RGB(0xFF, 0xFF, 0xFF)   /* white text                  */
#define BSOD_HL     RGB(0xCC, 0x88, 0xFF)   /* accent purple               */
#define BSOD_DIM    RGB(0x88, 0x66, 0xAA)   /* dimmed text                 */
#define BSOD_BAR_BG RGB(0x22, 0x00, 0x44)   /* progress bar background     */
#define BSOD_BAR_FG RGB(0xCC, 0x44, 0xFF)   /* progress bar fill           */
#define BSOD_RED    RGB(0xFF, 0x44, 0x44)   /* error highlight             */

/* ── freestanding string helpers ─────────────────────────────────────────── */
static int bs_len(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void u64_dec(char *buf, int size, uint64_t v)
{
    char tmp[21];
    int i = 20;
    tmp[20] = '\0';
    if (v == 0) {
        tmp[--i] = '0';
    } else {
        while (v > 0 && i > 0) {
            tmp[--i] = (char)('0' + (int)(v % 10u));
            v /= 10u;
        }
    }
    const char *s = tmp + i;
    int j = 0;
    while (j < size - 1 && s[j]) { buf[j] = s[j]; j++; }
    buf[j] = '\0';
}

static void bs_cpy(char *dst, const char *src, int max)
{
    int i = 0;
    while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void bs_cat(char *dst, const char *src, int max)
{
    int dl = bs_len(dst);
    int i  = 0;
    while (dl + i < max - 1 && src[i]) { dst[dl + i] = src[i]; i++; }
    dst[dl + i] = '\0';
}

/* ── Centered text helper ────────────────────────────────────────────────── */
static void bsod_puts_centered(uint32_t y, const char *s, uint32_t fg)
{
    uint32_t W = fb_width();
    int len = bs_len(s);
    uint32_t x = (len > 0 && (uint32_t)(len * FONT_W) < W)
                 ? (W - (uint32_t)(len * FONT_W)) / 2u
                 : 0u;
    font_puts_at(x, y, s, fg);
}

/* ── Progress bar helper ─────────────────────────────────────────────────── */
static void draw_progress_bar(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                              int pct)
{
    fb_fill_rect(x, y, w, h, BSOD_BAR_BG);
    fb_draw_rect(x, y, w, h, BSOD_HL);
    if (pct > 0) {
        uint32_t fill = (uint32_t)pct * (w - 2u) / 100u;
        if (fill > 0)
            fb_fill_rect(x + 1u, y + 1u, fill, h - 2u, BSOD_BAR_FG);
    }
}

/* Redraw just the progress line + bar at a given y, overwriting old text.  */
static void redraw_progress(uint32_t W, uint32_t pct_y, uint32_t bar_y,
                            uint32_t bar_w, int pct)
{
    /* Clear old percentage text line */
    fb_fill_rect(0u, pct_y, W, (uint32_t)FONT_H + 4u, BSOD_BG);

    char pct_str[24];
    /* Build "Diagnosing system... XX%" */
    const char *prefix = "Diagnosing system... ";
    char line[48];
    bs_cpy(line, prefix, (int)sizeof(line));
    char num[8];
    u64_dec(num, sizeof(num), (uint64_t)pct);
    bs_cat(line, num, (int)sizeof(line));
    bs_cat(line, "%", (int)sizeof(line));
    (void)pct_str;

    bsod_puts_centered(pct_y, line, BSOD_HL);
    draw_progress_bar((W - bar_w) / 2u, bar_y, bar_w, 14u, pct);
}

/* ── Main BSOD renderer ──────────────────────────────────────────────────── */
void bsod_trigger(const char *stop_code, const char *message)
{
    uint32_t W = fb_width();
    uint32_t H = fb_height();

    fb_fill_rect(0, 0, W, H, BSOD_BG);

    const uint32_t LINE = (uint32_t)FONT_H + 4u;
    uint32_t y = H / 8u;

    /* ── Logo / title ────────────────────────────────────────────────────── */
    bsod_puts_centered(y, "* MELON OS *", BSOD_HL);
    y += LINE;
    /* Thin accent line under title */
    uint32_t title_line_w = 160u;
    fb_hline((W - title_line_w) / 2u, y, title_line_w, BSOD_HL);
    y += LINE;

    /* ── Kernel panic banner ─────────────────────────────────────────────── */
    bsod_puts_centered(y, "!! KERNEL PANIC !!", BSOD_RED);
    y += LINE * 2u;

    /* ── Short message ───────────────────────────────────────────────────── */
    bsod_puts_centered(y, "The kernel encountered a fatal error and cannot continue.", BSOD_FG);
    y += LINE;
    bsod_puts_centered(y, "All unsaved work has been lost. System is now halted.", BSOD_DIM);
    y += LINE * 2u;

    /* ── Stop code + message ─────────────────────────────────────────────── */
    {
        char sc_line[80];
        bs_cpy(sc_line, "Error code : ", (int)sizeof(sc_line));
        bs_cat(sc_line, stop_code, (int)sizeof(sc_line));
        bsod_puts_centered(y, sc_line, BSOD_FG);
        y += LINE;
    }
    {
        char msg_line[80];
        bs_cpy(msg_line, "Fault      : ", (int)sizeof(msg_line));
        bs_cat(msg_line, message, (int)sizeof(msg_line));
        bsod_puts_centered(y, msg_line, BSOD_HL);
        y += LINE * 2u;
    }

    /* ── Memory stats ────────────────────────────────────────────────────── */
    {
        char mem_line[80];
        char num[24];
        bs_cpy(mem_line, "Memory     : ", (int)sizeof(mem_line));
        u64_dec(num, sizeof(num), pmm_free_pages());
        bs_cat(mem_line, num, (int)sizeof(mem_line));
        bs_cat(mem_line, " pages free / ", (int)sizeof(mem_line));
        u64_dec(num, sizeof(num), pmm_total_pages());
        bs_cat(mem_line, num, (int)sizeof(mem_line));
        bs_cat(mem_line, " total", (int)sizeof(mem_line));
        bsod_puts_centered(y, mem_line, BSOD_DIM);
        y += LINE * 2u;
    }

    /* ── Animated progress bar ───────────────────────────────────────────── */
    uint32_t pct_y  = y;
    uint32_t bar_w  = W / 2u;
    uint32_t bar_y  = pct_y + LINE + 2u;

    /* Draw initial state */
    redraw_progress(W, pct_y, bar_y, bar_w, 0);

    /* Animate from 0 → 100 */
    for (int pct = 0; pct <= 100; pct++) {
        redraw_progress(W, pct_y, bar_y, bar_w, pct);
        /* Short busy-wait per step so the bar visibly fills */
        for (volatile uint64_t _d = 0; _d < 18000000ULL; _d++) {}
    }

    y = bar_y + 14u + LINE;

    /* ── Halt message ────────────────────────────────────────────────────── */
    bsod_puts_centered(y, "System halted. Power off or reset to continue.", BSOD_DIM);

    /* Halt the CPU permanently */
    __asm__ volatile ("cli");
    for (;;)
        __asm__ volatile ("hlt");
}

/* ── Low-memory watchdog ─────────────────────────────────────────────────── */
void bsod_check_low_memory(void)
{
    if (pmm_free_pages() < (uint64_t)BSOD_LOW_MEM_PAGES) {
        char used[24], total[24];

        /* Build a message with actual numbers */
        char msg[80];
        u64_dec(used,  sizeof(used),  pmm_used_pages());
        u64_dec(total, sizeof(total), pmm_total_pages());
        bs_cpy(msg, "CRITICAL_MEMORY_EXHAUSTION (used ", (int)sizeof(msg));
        bs_cat(msg, used, (int)sizeof(msg));
        bs_cat(msg, "/", (int)sizeof(msg));
        bs_cat(msg, total, (int)sizeof(msg));
        bs_cat(msg, " pages)", (int)sizeof(msg));

        bsod_trigger("0x000000F4", msg);
    }
}

/* ── CPU exception handler (called from exceptions.asm) ────────────────── */

static const char *exc_names[32] = {
    "#DE Divide Error",      "#DB Debug",            "#NMI NMI Interrupt",
    "#BP Breakpoint",        "#OF Overflow",         "#BR BOUND Range Exceeded",
    "#UD Invalid Opcode",    "#NM Device Not Avail", "#DF Double Fault",
    "#MF Coprocessor Seg",   "#TS Invalid TSS",      "#NP Segment Not Present",
    "#SS Stack-Segment",     "#GP General Protection","#PF Page Fault",
    "#15 Reserved",          "#MF FPU Float",        "#AC Alignment Check",
    "#MC Machine Check",     "#XF SIMD Float",       "#VE Virt Exception",
    "#CP Control Protection","#22 Reserved",          "#23 Reserved",
    "#24 Reserved",          "#25 Reserved",          "#26 Reserved",
    "#27 Reserved",          "#VC VMM Comm",          "#29 Reserved",
    "#SX Security",          "#31 Reserved",
};

/* u64 → hex string helper (no leading-zero trimming) */
static void u64_hex(char *buf, int size, uint64_t v)
{
    static const char hx[] = "0123456789ABCDEF";
    char tmp[17];
    tmp[16] = '\0';
    for (int i = 15; i >= 0; i--) {
        tmp[i] = hx[v & 0xF];
        v >>= 4;
    }
    /* skip leading zeros, keep at least one digit */
    int i = 0;
    while (tmp[i] == '0' && i < 15) i++;
    int j = 0;
    while (j < size - 1 && tmp[i + j]) { buf[j] = tmp[i + j]; j++; }
    buf[j] = '\0';
}

void exception_handler_c(int vec, uint64_t ec, uint64_t rip,
                         uint64_t cs, uint64_t old_rsp,
                         const uint64_t *frame)
{
    /* frame points to [rsp] in exc_common (the bottom of the saved-reg block):
     *   frame[0]  = r11   frame[1]  = r10   frame[2]  = r9  (original)
     *   frame[3]  = r8    frame[4]  = rdi   frame[5]  = rsi (original)
     *   frame[6]  = rdx   frame[7]  = rcx   frame[8]  = rax (original)
     *   frame[9]  = vec   frame[10] = ec    frame[11] = rip_fault
     *   frame[12] = cs    frame[13] = rflags frame[14] = old_rsp
     *   frame[15] = ss
     * In 64-bit mode CPU always saves RSP/SS even for same-privilege faults.
     * For `call bad_fn`: *(old_rsp) = return address from that call. */
    uint64_t ret_addr = 0;
    if (old_rsp >= 0x100000ULL && old_rsp < 0x800000ULL)
        ret_addr = *(volatile const uint64_t *)old_rsp;

    /* ── Emit crash info to COM1 (visible with QEMU -serial stdio) ──────── */
    serial_puts("\r\n[EXCEPTION] vec=");
    serial_hex64((uint64_t)(unsigned)vec);
    serial_puts(" ec=");
    serial_hex64(ec);
    serial_puts(" rip=");
    serial_hex64(rip);
    serial_puts(" cs=");
    serial_hex64(cs);
    serial_puts("\r\n");
    serial_puts("[REGS] rax="); serial_hex64(frame[8]);
    serial_puts(" rbx=? rcx="); serial_hex64(frame[7]);
    serial_puts(" rdx="); serial_hex64(frame[6]);
    serial_puts("\r\n");
    serial_puts("[REGS] rsi="); serial_hex64(frame[5]);
    serial_puts(" rdi="); serial_hex64(frame[4]);
    serial_puts(" r8=");  serial_hex64(frame[3]);
    serial_puts(" r9=");  serial_hex64(frame[2]);
    serial_puts("\r\n");
    serial_puts("[REGS] r10="); serial_hex64(frame[1]);
    serial_puts(" r11="); serial_hex64(frame[0]);
    serial_puts(" old_rsp="); serial_hex64(old_rsp);
    serial_puts(" ret="); serial_hex64(ret_addr);
    serial_puts("\r\n");
    char code_str[24] = "EXC_0x";
    char hex[20];
    char msg[256];

    u64_hex(hex, sizeof(hex), (uint64_t)(unsigned)vec);
    bs_cat(code_str, hex, (int)sizeof(code_str));

    const char *name = (vec >= 0 && vec < 32) ? exc_names[vec] : "Unknown";
    bs_cpy(msg, name, (int)sizeof(msg));
    bs_cat(msg, " | EC=0x", (int)sizeof(msg));
    u64_hex(hex, sizeof(hex), ec);
    bs_cat(msg, hex, (int)sizeof(msg));
    bs_cat(msg, " | RIP=0x", (int)sizeof(msg));
    u64_hex(hex, sizeof(hex), rip);
    bs_cat(msg, hex, (int)sizeof(msg));
    bs_cat(msg, " CS=0x", (int)sizeof(msg));
    u64_hex(hex, sizeof(hex), cs);
    bs_cat(msg, hex, (int)sizeof(msg));
    bs_cat(msg, " RSP=0x", (int)sizeof(msg));
    u64_hex(hex, sizeof(hex), old_rsp);
    bs_cat(msg, hex, (int)sizeof(msg));
    bs_cat(msg, " RET=0x", (int)sizeof(msg));
    u64_hex(hex, sizeof(hex), ret_addr);
    bs_cat(msg, hex, (int)sizeof(msg));
    /* Also show RAX (often the struct pointer in a method call) */
    bs_cat(msg, " RAX=0x", (int)sizeof(msg));
    u64_hex(hex, sizeof(hex), frame[8]);
    bs_cat(msg, hex, (int)sizeof(msg));

    bsod_trigger(code_str, msg);
    /* bsod_trigger never returns */
}
