#include "timer.h"
#include "port.h"

#define PIT_CH0_PORT   0x40
#define PIT_CMD_PORT   0x43
#define PIT_INPUT_HZ   1193182u

static uint16_t s_divisor = 0;
static uint16_t s_last_count = 0;
static uint32_t s_tick_hz = 0;
static uint32_t s_partial_counts = 0;
static uint64_t s_ticks = 0;

static uint16_t pit_read_count(void)
{
    outb(PIT_CMD_PORT, 0x00);

    uint16_t lo = inb(PIT_CH0_PORT);
    uint16_t hi = inb(PIT_CH0_PORT);
    uint16_t count = (uint16_t)(lo | (hi << 8));

    if (count == 0)
        count = s_divisor;
    if (s_divisor && count > s_divisor)
        count = s_divisor;
    return count;
}

void timer_init(uint32_t hz)
{
    uint32_t divisor;

    if (hz == 0)
        hz = TIMER_DEFAULT_HZ;

    divisor = (PIT_INPUT_HZ + hz / 2u) / hz;
    if (divisor == 0)
        divisor = 1;
    if (divisor > 0xFFFFu)
        divisor = 0xFFFFu;

    outb(PIT_CMD_PORT, 0x34);
    outb(PIT_CH0_PORT, (uint8_t)(divisor & 0xFFu));
    outb(PIT_CH0_PORT, (uint8_t)((divisor >> 8) & 0xFFu));

    s_divisor = (uint16_t)divisor;
    s_tick_hz = (PIT_INPUT_HZ + divisor / 2u) / divisor;
    s_partial_counts = 0;
    s_ticks = 0;
    s_last_count = pit_read_count();
}

uint32_t timer_update(void)
{
    if (!s_divisor)
        return 0;

    uint16_t current = pit_read_count();
    uint32_t delta_counts;

    if (s_last_count >= current)
        delta_counts = (uint32_t)(s_last_count - current);
    else
        delta_counts = (uint32_t)s_last_count + (uint32_t)s_divisor - (uint32_t)current;

    s_last_count = current;
    s_partial_counts += delta_counts;

    uint32_t elapsed = s_partial_counts / (uint32_t)s_divisor;
    s_partial_counts %= (uint32_t)s_divisor;
    s_ticks += elapsed;
    return elapsed;
}

uint32_t timer_hz(void)
{
    return s_tick_hz ? s_tick_hz : TIMER_DEFAULT_HZ;
}

uint64_t timer_ticks(void)
{
    return s_ticks;
}

uint64_t timer_millis(void)
{
    return (s_ticks * 1000u) / (uint64_t)timer_hz();
}