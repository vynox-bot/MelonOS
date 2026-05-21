#include "rtl8139.h"
#include "pci.h"
#include "../core/port.h"

/* ── RTL8139 PCI identity ────────────────────────────────────────────────── */
#define RTL_VENDOR   0x10ECu
#define RTL_DEVICE   0x8139u

/* ── Register offsets (relative to I/O base) ─────────────────────────────── */
#define RTL_IDR0      0x00u   /* MAC address, 6 bytes                        */
#define RTL_MAR0      0x08u   /* Multicast filter, 8 bytes                   */
#define RTL_TSD0      0x10u   /* TX Status Descriptors 0-3 (4 × 4 bytes)    */
#define RTL_TSAD0     0x20u   /* TX Start Addresses     0-3 (4 × 4 bytes)   */
#define RTL_RBSTART   0x30u   /* RX Buffer Start Address (32-bit)            */
#define RTL_CR        0x37u   /* Command Register                            */
#define RTL_CAPR      0x38u   /* Current Address of Packet Read (16-bit)    */
#define RTL_IMR       0x3Cu   /* Interrupt Mask Register (16-bit)            */
#define RTL_ISR       0x3Eu   /* Interrupt Status Register (16-bit)          */
#define RTL_TCR       0x40u   /* TX Configuration Register (32-bit)          */
#define RTL_RCR       0x44u   /* RX Configuration Register (32-bit)          */
#define RTL_CONFIG1   0x52u   /* Config Register 1                           */

/* ── CR bits ─────────────────────────────────────────────────────────────── */
#define CR_RST        0x10u   /* Software Reset                              */
#define CR_RE         0x08u   /* Receiver Enable                             */
#define CR_TE         0x04u   /* Transmitter Enable                          */
#define CR_BUFE       0x01u   /* RX Buffer Empty                             */

/* ── TSD bits ────────────────────────────────────────────────────────────── */
#define TSD_TOK       (1u << 15)  /* Transmit OK                            */
#define TSD_TUN       (1u << 14)  /* TX FIFO Underrun                       */
#define TSD_OWN       (1u << 13)  /* Driver owns descriptor (NIC done)      */
/* Writing length with bit13=0 hands the descriptor to the NIC.             */

/* ── RCR value: accept all, 8 K+16 buffer, wrap, max DMA burst ──────────── */
#define RCR_SETUP     0x0000078Fu
/* bits 3:0   = 0x0F  — accept all (broadcast + multicast + any physical)  */
/* bit  7     = 0x80  — WRAP: buffer wraps instead of stopping              */
/* bits 10:8  = 0x700 — MXDMA = 111b = unlimited DMA burst                 */
/* bits 12:11 = 0     — RBLEN = 8 K + 16 bytes                             */

/* ── TCR value ───────────────────────────────────────────────────────────── */
#define TCR_SETUP     0x00000600u
/* bits 10:8 = 110b — MXDMA = 1024-byte TX DMA burst                       */
/* IFG default (bits 25:24 = 11b set automatically after reset)             */

/* ── Buffer sizes ────────────────────────────────────────────────────────── */
#define RX_BUF_SIZE   (8192 + 16 + 1500)  /* 8 K ring + wrap safety margin */
#define TX_BUF_COUNT  4
#define TX_BUF_SIZE   1536    /* must be ≥ max frame size, 4-byte aligned   */

/* ── Static DMA buffers (physical == virtual in our flat-memory kernel) ──── */
static uint8_t s_rx_buf[RX_BUF_SIZE]                   __attribute__((aligned(4)));
static uint8_t s_tx_buf[TX_BUF_COUNT][TX_BUF_SIZE]     __attribute__((aligned(4)));

/* ── Driver state ────────────────────────────────────────────────────────── */
static uint16_t s_io   = 0;       /* I/O base (0 = not initialized)         */
static uint8_t  s_mac[6];         /* hardware MAC address                   */
static uint16_t s_rx_rd = 0;      /* software RX ring read pointer          */
static int      s_tx_cur = 0;     /* next TX descriptor to use (0-3)        */

/* Debug export: I/O base, useful for diagnostics */
uint16_t rtl8139_dbg_io_base = 0;

/* ── I/O helpers ─────────────────────────────────────────────────────────── */
static uint8_t  rl8 (uint8_t r) { return inb((uint16_t)(s_io + r)); }
static uint16_t rl16(uint8_t r) { return inw((uint16_t)(s_io + r)); }
static void     wl8 (uint8_t r, uint8_t  v) { outb((uint16_t)(s_io + r), v); }
static void     wl16(uint8_t r, uint16_t v) { outw((uint16_t)(s_io + r), v); }
static void     wl32(uint8_t r, uint32_t v) { outl((uint16_t)(s_io + r), v); }

/* Suppress "defined but not used" for rl16 in case only poll uses it */
static uint16_t _rl16_ref __attribute__((unused));

/* ── Public API ──────────────────────────────────────────────────────────── */

int rtl8139_init(void)
{
    uint8_t bus, dev, fn;
    if (!pci_find_device(RTL_VENDOR, RTL_DEVICE, &bus, &dev, &fn))
        return 0;

    pci_enable_bus_master(bus, dev, fn);
    s_io = (uint16_t)(pci_bar0_io(bus, dev, fn) & 0xFFFFu);
    rtl8139_dbg_io_base = s_io;

    /* Power on */
    wl8(RTL_CONFIG1, 0x00u);

    /* Read MAC address BEFORE software reset — QEMU RTL8139 emulation may
     * clear IDR registers during CR_RST, so we snapshot them here. */
    for (int i = 0; i < 6; i++)
        s_mac[i] = inb((uint16_t)(s_io + RTL_IDR0 + (uint8_t)i));

    /* Software reset — wait up to ~1 M iterations */
    wl8(RTL_CR, CR_RST);
    for (uint32_t i = 0; i < 1000000u; i++) {
        if (!(rl8(RTL_CR) & CR_RST)) break;
    }

    /* Mask + clear all interrupts (we poll) */
    wl16(RTL_IMR, 0x0000u);
    wl16(RTL_ISR, 0xFFFFu);

    /* Set RX ring buffer base address (physical == virtual here) */
    wl32(RTL_RBSTART, (uint32_t)(uintptr_t)s_rx_buf);

    /* TX descriptor physical addresses */
    for (int i = 0; i < TX_BUF_COUNT; i++)
        outl((uint16_t)(s_io + RTL_TSAD0 + (uint8_t)(i * 4)),
             (uint32_t)(uintptr_t)s_tx_buf[i]);

    /* Configure RX and TX */
    wl32(RTL_RCR, RCR_SETUP);
    wl32(RTL_TCR, TCR_SETUP);

    /* Enable RX + TX */
    wl8(RTL_CR, CR_RE | CR_TE);

    s_rx_rd  = 0;
    s_tx_cur = 0;
    return 1;
}

int rtl8139_available(void)
{
    return (s_io != 0);
}

void rtl8139_get_mac(uint8_t mac[6])
{
    for (int i = 0; i < 6; i++) mac[i] = s_mac[i];
}

int rtl8139_send(const void *data, uint16_t len)
{
    if (!s_io || len < 14u || len > (uint16_t)(TX_BUF_SIZE))
        return 0;

    /* Copy frame into the current TX buffer */
    const uint8_t *src = (const uint8_t *)data;
    uint8_t *dst = s_tx_buf[s_tx_cur];
    for (uint16_t i = 0; i < len; i++)
        dst[i] = src[i];

    /* Write length to TSD — clears OWN bit (bit13=0), handing to NIC */
    uint8_t  n   = (uint8_t)s_tx_cur;
    uint16_t tsd = (uint16_t)(RTL_TSD0 + n * 4u);
    outl((uint16_t)(s_io + tsd), (uint32_t)len);

    /* Poll until TOK (bit15) or error bits (28,29,30,31) are set */
    uint32_t status;
    for (uint32_t i = 0; i < 1000000u; i++) {
        status = inl((uint16_t)(s_io + tsd));
        if (status & (TSD_TOK | (0xFu << 28))) break;
    }

    s_tx_cur = (s_tx_cur + 1) & 3;
    return (status & TSD_TOK) ? 1 : 0;
}

uint16_t rtl8139_poll(void *buf, uint16_t maxlen)
{
    if (!s_io) return 0;

    /* CR bit0 (BUFE) set means the RX ring is empty */
    if (rl8(RTL_CR) & CR_BUFE) return 0;

    /* The 4-byte packet header sits at the current read offset in the ring */
    uint32_t off  = (uint32_t)s_rx_rd % (uint32_t)(RX_BUF_SIZE);
    uint8_t *hdr  = s_rx_buf + off;

    uint16_t pkt_status = (uint16_t)((uint16_t)hdr[0] | ((uint16_t)hdr[1] << 8));
    uint16_t pkt_len    = (uint16_t)((uint16_t)hdr[2] | ((uint16_t)hdr[3] << 8));

    /* ROK (bit0) must be set; otherwise discard and re-sync */
    if (!(pkt_status & 0x0001u)) {
        /* Reset the CAPR to CBR to recover */
        uint16_t cbr = rl16(RTL_CAPR + 2u);  /* CBR is at 0x3A */
        s_rx_rd = cbr;
        wl16(RTL_CAPR, (uint16_t)(cbr - 0x10u));
        return 0;
    }

    /* pkt_len includes 4-byte CRC — strip it */
    uint16_t data_len = (pkt_len > 4u) ? pkt_len - 4u : 0u;
    if (data_len > maxlen) data_len = maxlen;

    /* Copy payload (handle ring wrap-around byte by byte) */
    uint8_t *out  = (uint8_t *)buf;
    uint32_t base = (off + 4u);           /* skip 4-byte header */
    for (uint16_t i = 0; i < data_len; i++)
        out[i] = s_rx_buf[(base + i) % (uint32_t)(RX_BUF_SIZE)];

    /* Advance read pointer: skip header (4) + packet (pkt_len), 4-byte align */
    s_rx_rd = (uint16_t)((s_rx_rd + 4u + pkt_len + 3u) & ~3u);

    /* Update CAPR; subtract 0x10 per RTL8139 spec */
    wl16(RTL_CAPR, (uint16_t)(s_rx_rd - 0x10u));

    return data_len;
}
