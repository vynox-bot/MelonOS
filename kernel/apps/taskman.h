#pragma once
#include <stdint.h>

/* Open the Task Manager window (or focus it if already open). */
void taskman_open(void);

/* Periodic refresh — call every timer tick from the main event loop. */
void taskman_tick(uint32_t elapsed_ticks);
