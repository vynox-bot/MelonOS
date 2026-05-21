#pragma once

#include <stdint.h>

#define TIMER_DEFAULT_HZ  100u

/*
 * Polled PIT timer.
 *
 * This is not interrupt-driven yet: the kernel must call timer_update()
 * regularly from the main loop to accumulate elapsed ticks.
 */
void timer_init(uint32_t hz);

/* Poll the PIT and accumulate elapsed ticks. Returns newly elapsed ticks. */
uint32_t timer_update(void);

/* Return the configured tick frequency, adjusted to the programmed divisor. */
uint32_t timer_hz(void);

/* Return total elapsed timer ticks since timer_init(). */
uint64_t timer_ticks(void);

/* Return approximate elapsed milliseconds since timer_init(). */
uint64_t timer_millis(void);