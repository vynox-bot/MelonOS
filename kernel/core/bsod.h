#pragma once

/*
 * bsod.h — Blue Screen of Death
 *
 * bsod_trigger(stop_code, message) — display the BSOD screen with the given
 *   stop code string (e.g. "0x000000EF") and a short human-readable message,
 *   then halt the CPU permanently.
 *
 * bsod_check_low_memory() — call periodically from the main event loop;
 *   triggers a BSOD with CRITICAL_MEMORY_EXHAUSTION if free pages drop
 *   below BSOD_LOW_MEM_PAGES.
 */

/* Pages remaining threshold at which a low-memory BSOD is triggered (~512 KB). */
#define BSOD_LOW_MEM_PAGES  128

void bsod_trigger(const char *stop_code, const char *message);
void bsod_check_low_memory(void);
