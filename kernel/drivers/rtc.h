#pragma once
#include <stdint.h>

/*
 * rtc.h — CMOS Real-Time Clock reader
 *
 * Reads the current time directly from the CMOS RTC via I/O ports 0x70/0x71.
 * No interrupts required; all reads are polled.
 */

/*
 * Read the current hour, minute, and second from the CMOS RTC.
 * Results are in 24-hour format.  Handles both BCD and binary RTC modes.
 * Spins briefly if an update is in progress to avoid reading torn values.
 */
void rtc_read_time(int *h, int *m, int *s);

/*
 * Save/load the timezone offset (in minutes from UTC) to/from the
 * CMOS user-RAM area (bytes 0x34/0x35/0x36).  The value persists
 * across reboots because CMOS is battery-backed.
 *
 * rtc_cmos_load_tz: returns 0 if no valid offset has been saved yet.
 */
void rtc_cmos_save_tz(int minutes);
int  rtc_cmos_load_tz(void);
