#include <stdint.h>
#include <stddef.h>
#include "pmm.h"
#include "heap.h"
#include "boot_info.h"
#include "fb.h"
#include "font.h"
#include "diagnostics.h"
#include "editor.h"
#include "files.h"
#include "desktop.h"
#include "vfs.h"
#include "taskbar.h"
#include "mouse.h"
#include "cursor.h"
#include "startmenu.h"
#include "window.h"
#include "keyboard.h"
#include "timer.h"
#include "terminal.h"
#include "settings.h"
#include "regedit.h"
#include "browser.h"
#include "bsod.h"
#include "image.h"
#include "net_info.h"
#include "rtc.h"
#include "timezone.h"
#include "rtl8139.h"
#include "net.h"
#include "arp.h"
#include "dhcp.h"
#include "dns.h"
#include "doom.h"
#include "notify.h"
#include "gdt.h"
#include "tss.h"
#include "syscall_handler.h"
#include "sched.h"
#include "taskman.h"
#include "alttab.h"

/* ── Demo window paint callback ─────────────────────────────────────────── */
static void demo_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    /* Colour swatches */
    uint32_t sw = cw / 4;
    uint32_t sh = (ch / 2 > 32) ? 32 : ch / 2;
    uint32_t colours[4] = {
        RGB(0xE0,0x40,0x40), RGB(0x40,0xC0,0x60),
        RGB(0x40,0x80,0xFF), RGB(0xFF,0xCC,0x00),
    };
    for (uint32_t i = 0; i < 4; i++)
        fb_fill_rect(cx + i * sw, cy + 8, sw - 2, sh, colours[i]);

    font_puts_at(cx + 8, cy + sh + 16, "MelonOS window system", WIN_C_TITLE_FG);
    font_puts_at(cx + 8, cy + sh + 34, "Drag titlebar | O=max | X=close",
                 RGB(0x88, 0x88, 0xAA));
}

void kernel_main(void)
{
    /* Install exception handlers FIRST so any crash shows a BSOD instead of
     * silently triple-faulting.  Must be done before pmm_init/heap_init. */
    extern void idt_init(void);
    idt_init();

    /* ── GDT / TSS / SYSCALL ────────────────────────────────────────────── */
    tss_init();   /* must come before gdt_init (fills TSS descriptor slots) */
    gdt_init();   /* install new GDT + reload segments + LTR */
    extern void syscall_init(void *kstack_top);
    /* Stack is set properly by process_exec() before entering ring-3.
     * NULL here is safe: no user code runs until then. */
    syscall_init((void *)0);

    pmm_init();
    heap_init();
    vfs_init();
    desktop_load_config();
    fb_init(get_boot_info());

    /* ── Linux-style boot log ────────────────────────────────────────────── */
    image_boot_init();
    /* 10 fixed steps + up to 4 network steps + 1 "Starting desktop" = 14 */
    image_boot_set_steps(14);
    image_boot_log("Loaded kernel image");
    image_boot_log("Physical memory manager");
    image_boot_log("Heap allocator");
    image_boot_log("Virtual filesystem");

    /* ── Mouse + keyboard + timer ────────────────────────────────────────── */
    mouse_init();
    image_boot_log("PS/2 mouse");
    keyboard_init();
    image_boot_log("PS/2 keyboard");
    timer_init(TIMER_DEFAULT_HZ);
    image_boot_log("PIT timer");
    sched_init();   /* must come after timer_init so IRQ0 is already programmed */
    cursor_init(fb_width() / 2, fb_height() / 2);
    image_boot_log("Cursor");

    /* ── Clock / timezone ────────────────────────────────────────────────── */
    timezone_set_offset(rtc_cmos_load_tz());
    image_boot_log("RTC / timezone");

    /* ── Network ─────────────────────────────────────────────────────────── */
    rtl8139_init();
    if (rtl8139_available()) {
        image_boot_log("RTL8139 NIC");
        net_init();
        if (dhcp_request() && net_gateway) {
            image_boot_log("DHCP — got IP");
            uint8_t gw_mac[6];
            arp_resolve(net_gateway, gw_mac);
            image_boot_log("ARP gateway");
            dns_resolve("example.com", &net_dns_boot_ip);
            image_boot_log("DNS resolver");
        } else {
            image_boot_log_fail("DHCP — no lease");
        }
    } else {
        image_boot_log_fail("RTL8139 NIC — not found");
    }

    image_boot_log("Starting desktop...");

    /* ── Boot splash → logo ──────────────────────────────────────────────── */
    image_boot_finish();

    /* ── Initial scene ───────────────────────────────────────────────────── */
    uint32_t W = fb_width();
    uint32_t H = fb_height();
    wm_init();
    desktop_draw();

    /* Demo window centred on screen */
    win_create((int32_t)(W / 2 - 180), (int32_t)(H / 2 - 110),
               360, 220, "Welcome", demo_paint, NULL);

    cursor_draw();

    /* ── Main event loop ─────────────────────────────────────────────────── */
    uint8_t prev_buttons = 0;
    uint64_t last_clock_sec = (uint64_t)-1;
    for (;;) {
        int any = 0;

        uint32_t elapsed_ticks = timer_update();
        if (elapsed_ticks > 0) {
            any = 1;
            diagnostics_tick(elapsed_ticks);
            doom_tick(elapsed_ticks);
            notify_tick(elapsed_ticks);
            taskman_tick(elapsed_ticks);
            bsod_check_low_memory();
            /* Redraw clock once per second */
            uint64_t now_sec = timer_ticks() / (uint64_t)timer_hz();
            if (now_sec != last_clock_sec) {
                last_clock_sec = now_sec;
                taskbar_draw_clock();
            }
        }

        /* 1. Keyboard → active app prompt, else terminal */
        if (keyboard_update())
            any = 1;

        alttab_tick();   /* commit focus when Alt is released */

        char key = keyboard_poll();
        if (key) {
            any = 1;
            cursor_erase();
            if (key == KEY_TAB && (keyboard_is_down(KBD_RAW_LEFTCTRL) ||
                                    keyboard_is_down(KBD_RAW_RIGHTCTRL))) {
                alttab_trigger();   /* Ctrl+Tab: cycle window switcher */
            } else if (!alttab_active() && startmenu_is_open() && startmenu_key(key)) {
                /* key consumed by start menu search */
            } else if (!alttab_active() && !doom_consumes_text_input() &&
                !settings_key(key) && !editor_key(key) && !files_key(key) && !regedit_key(key) && !browser_key(key))
                terminal_key(key);
            cursor_draw();
        }

        /* 2. Mouse */
        mouse_packet_t pkt;
        if (mouse_poll(&pkt)) {
            any = 1;

            cursor_erase();
            cursor_move(pkt.dx, pkt.dy);

            if (pkt.scroll != 0)
                wm_scroll_event(pkt.scroll);

            int consumed = wm_mouse_event(cursor_x(), cursor_y(),
                                          pkt.buttons, prev_buttons);
            if (!consumed) {
                uint8_t clicked = (pkt.buttons & MOUSE_BTN_LEFT) & ~prev_buttons;
                if (clicked) {
                    uint32_t cx = cursor_x();
                    uint32_t cy = cursor_y();

                    if (startmenu_is_open()) {
                        if (startmenu_hit(cx, cy))
                            startmenu_click(cx, cy);
                        else {
                            startmenu_close();
                            taskbar_draw();
                        }
                    } else if (taskbar_hit_start(cx, cy)) {
                        startmenu_open();
                    } else if (taskbar_hit_terminal(cx, cy)) {
                        regedit_maybe_shutdown();
                        terminal_open();
                    } else if (taskbar_hit_files(cx, cy)) {
                        regedit_maybe_shutdown();
                        files_open();
                    } else if (taskbar_hit_settings(cx, cy)) {
                        regedit_maybe_shutdown();
                        settings_open();
                    } else if (taskbar_hit_diag(cx, cy)) {
                        regedit_maybe_shutdown();
                        diagnostics_open();
                    } else if (taskbar_hit_taskman(cx, cy)) {
                        taskman_open();
                    } else if (taskbar_hit_net(cx, cy)) {
                        net_info_open();
                    } else if (taskbar_hit_clock(cx, cy)) {
                        settings_open_datetime();
                    } else {
                        /* Running-app strip — focus the clicked window */
                        window_t *rw = taskbar_hit_running_app(cx, cy);
                        if (rw) {
                            win_focus(rw);
                            win_draw(rw);
                            taskbar_draw();
                        } else {
                            /* Desktop icon double-click */
                            desktop_icon_dblclick(cx, cy, (uint32_t)timer_ticks());
                        }
                    }
                }
            }

            cursor_draw();
            prev_buttons = pkt.buttons;
        }

        /* 3. Nothing happened — yield the CPU briefly */
        if (!any)
            __asm__ volatile ("pause");
    }
}


