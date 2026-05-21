#pragma once

/*
 * console.h — Lightweight process output window.
 *
 * Usage:
 *   console_begin("hello.elf");   // opens the window
 *   int code = process_exec(...); // sys_write goes here automatically
 *   console_end(code);            // shows exit banner, window stays open
 *
 * sys_write routes to console_write() whenever console_is_active().
 */

void console_begin(const char *prog_name);
void console_write(const char *buf, int len);
void console_end(int exit_code);
int  console_is_active(void);
