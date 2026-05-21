#include "rtc.h"
#include "port.h"
#include "timezone.h"
#include "ata.h"

/* CMOS register indices */
#define CMOS_REG_SECS   0x00
#define CMOS_REG_MINS   0x02
#define CMOS_REG_HOURS  0x04
#define CMOS_REG_STATUS_A 0x0A
#define CMOS_REG_STATUS_B 0x0B

/* Status A: bit 7 = Update In Progress */
#define CMOS_UIP_FLAG   0x80
/* Status B: bit 2 = binary mode (0 = BCD), bit 1 = 24-hour mode */
#define CMOS_BINARY_MODE 0x04
#define CMOS_24HR_MODE   0x02

static uint8_t cmos_read(uint8_t reg)
{
    outb(0x70, reg);
    return inb(0x71);
}

/* ── Disk timezone persistence
/* Stored at LBA 65000 (end of the 32 MiB image, clear of all other data).   */
/* Sector layout (little-endian):                                             */
/*   bytes  0-3: magic 0x4D4C5A01                                             */
/*   bytes  4-7: int32  offset_minutes                                        */
/*   bytes  8-11: uint32 offset ^ 0xDEADBEEF (integrity check)               */
#define TZ_CONFIG_LBA  65000u
#define TZ_DISK_MAGIC  0x4D4C5A01u

void rtc_cmos_save_tz(int minutes)
{
    static uint8_t buf[512];
    for (int i = 0; i < 512; i++) buf[i] = 0;

    uint32_t magic = TZ_DISK_MAGIC;
    uint32_t off   = (uint32_t)(int32_t)minutes;
    uint32_t chk   = off ^ 0xDEADBEEFu;

    buf[0] = (uint8_t)(magic & 0xFFu);
    buf[1] = (uint8_t)((magic >>  8) & 0xFFu);
    buf[2] = (uint8_t)((magic >> 16) & 0xFFu);
    buf[3] = (uint8_t)((magic >> 24) & 0xFFu);
    buf[4] = (uint8_t)(off & 0xFFu);
    buf[5] = (uint8_t)((off >>  8) & 0xFFu);
    buf[6] = (uint8_t)((off >> 16) & 0xFFu);
    buf[7] = (uint8_t)((off >> 24) & 0xFFu);
    buf[8] = (uint8_t)(chk & 0xFFu);
    buf[9] = (uint8_t)((chk >>  8) & 0xFFu);
    buf[10]= (uint8_t)((chk >> 16) & 0xFFu);
    buf[11]= (uint8_t)((chk >> 24) & 0xFFu);

    ata_write_sectors(TZ_CONFIG_LBA, 1, buf);
}

int rtc_cmos_load_tz(void)
{
    static uint8_t buf[512];
    ata_read_sectors(TZ_CONFIG_LBA, 1, buf);

    uint32_t magic = (uint32_t)buf[0]
                   | ((uint32_t)buf[1] <<  8)
                   | ((uint32_t)buf[2] << 16)
                   | ((uint32_t)buf[3] << 24);
    if (magic != TZ_DISK_MAGIC) return 0;

    uint32_t raw = (uint32_t)buf[4]
                 | ((uint32_t)buf[5] <<  8)
                 | ((uint32_t)buf[6] << 16)
                 | ((uint32_t)buf[7] << 24);
    uint32_t chk = (uint32_t)buf[8]
                 | ((uint32_t)buf[9] <<  8)
                 | ((uint32_t)buf[10] << 16)
                 | ((uint32_t)buf[11] << 24);
    if (chk != (raw ^ 0xDEADBEEFu)) return 0;

    int offset = (int)(int32_t)raw;
    if (offset < -720 || offset > 840) return 0;
    return offset;
}

static uint8_t bcd_to_bin(uint8_t val)
{
    return (uint8_t)((val & 0x0F) + (val >> 4) * 10u);
}

void rtc_read_time(int *h, int *m, int *s)
{
    /* Wait for any in-progress update to finish */
    while (cmos_read(CMOS_REG_STATUS_A) & CMOS_UIP_FLAG) {}

    uint8_t sec  = cmos_read(CMOS_REG_SECS);
    uint8_t min  = cmos_read(CMOS_REG_MINS);
    uint8_t hour = cmos_read(CMOS_REG_HOURS);
    uint8_t regb = cmos_read(CMOS_REG_STATUS_B);

    /* Convert BCD → binary if the RTC is not in binary mode */
    if (!(regb & CMOS_BINARY_MODE)) {
        sec  = bcd_to_bin(sec);
        min  = bcd_to_bin(min);
        /* Hour may have PM bit in 12-hour BCD mode */
        uint8_t pm = (hour & 0x80);
        hour = bcd_to_bin((uint8_t)(hour & 0x7F));
        if (pm) hour = (uint8_t)((hour + 12u) % 24u);
    } else if (!(regb & CMOS_24HR_MODE)) {
        /* Binary 12-hour mode: top bit = PM */
        if (hour & 0x80) {
            hour = (uint8_t)(((hour & 0x7F) + 12u) % 24u);
        }
    }

    *h = (int)hour;
    *m = (int)min;
    *s = (int)sec;

    /* Apply timezone offset */
    int total = *h * 60 + *m + timezone_offset_minutes();
    /* Wrap into [0, 1440) */
    total = ((total % 1440) + 1440) % 1440;
    *h = total / 60;
    *m = total % 60;
}
