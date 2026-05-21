#pragma once

#include <stdint.h>

/* Open or focus the diagnostics window. */
void diagnostics_open(void);

/* Periodic refresh hook driven by timer ticks from the main loop. */
void diagnostics_tick(uint32_t elapsed_ticks);