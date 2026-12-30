/*
 * wifi-probe: BCM2711 (Raspberry Pi 4) SDIO probe for the CYW43455.
 *
 * Enumerates the SDIO card on the Arasan SDHCI controller at 0xfe300000
 * (GPIO34..39 ALT3, WL_ON expgpio 1), prints the SDIO identification and
 * reads the chip ID register through function 1's backplane window.
 *
 * Adapted from the BCM2712 wifi-probe.c of the Raspberry Pi 5 BSP.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include "sdhc.h"

static int verbose;

static int io_rd(unsigned fn, uint32_t addr, uint8_t *val)
{
    return sdio_read_1(fn, addr, val);
}

static int io_wr(unsigned fn, uint32_t addr, uint8_t val)
{
    return sdio_write_1(fn, addr, val);
}

static int bp_rd32(uint32_t addr, uint32_t *val)
{
    uint8_t b[4];
    if (io_wr(1, 0x1000a, (uint8_t)((addr >> 8) & 0x80U)) != 0 ||
        io_wr(1, 0x1000b, (uint8_t)(addr >> 16)) != 0 ||
        io_wr(1, 0x1000c, (uint8_t)(addr >> 24)) != 0) {
        return -1;
    }
    /* bit 15 of the offset selects 4-byte access */
    if (sdio_read_ext(1, (addr & 0x7fffU) | 0x8000U, b, 4, 1) != 0) return -1;
    *val = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 0;
}

int main(int argc, char **argv)
{
    int opt;
    uint32_t hz = 25000000;
    uint32_t r = 0;
    uint8_t v = 0, cis[3];

    while ((opt = getopt(argc, argv, "v1Rf:A")) != -1) {
        switch (opt) {
        case 'v': verbose++; sdhc_verbose = verbose; break;
        case '1': sdhc_1bit = 1; break;
        case 'R': sdhc_power_cycle = 1; break;
        case 'f': hz = (uint32_t)strtoul(optarg, NULL, 0); break;
        case 'A': sdhc_pio = 0; break;
        default: return EXIT_FAILURE;
        }
    }
    sdhc_verbose = verbose;

    if (sdhc_init(hz) != 0) {
        printf("wifi-probe: SDIO init failed\n");
        return EXIT_FAILURE;
    }
    printf("SDIO card up at %u Hz (base clock %u Hz)\n", hz, sdhc_baseclk_hz);

    (void)sdio_set_blocklen(1, 64);
    (void)sdio_set_blocklen(2, 512);

    if (io_rd(0, 0x00, &v) == 0) printf("CCCR/SDIO revision %02x\n", v);
    if (io_rd(0, 0x08, &v) == 0) printf("card capability %02x\n", v);
    if (io_rd(0, 0x13, &v) == 0) printf("high-speed register %02x\n", v);

    /* manufacturer ID tuple (0x20) in the common CIS */
    if (io_rd(0, 0x09, &cis[0]) == 0 && io_rd(0, 0x0a, &cis[1]) == 0 && io_rd(0, 0x0b, &cis[2]) == 0) {
        uint32_t p = cis[0] | ((uint32_t)cis[1] << 8) | ((uint32_t)cis[2] << 16);
        for (int n = 0; n < 32 && p != 0; n++) {
            uint8_t code, link, d[4];
            if (io_rd(0, p, &code) != 0 || code == 0xff) break;
            if (io_rd(0, p + 1, &link) != 0) break;
            if (code == 0x20 && link >= 4) {
                for (unsigned i = 0; i < 4; i++) (void)io_rd(0, p + 2 + i, &d[i]);
                printf("SDIO manufacturer %04x, card %04x\n", d[0] | (d[1] << 8), d[2] | (d[3] << 8));
                break;
            }
            p += 2U + link;
        }
    }

    /* function 1 = backplane access */
    if (sdio_function_enable(1) != 0) { printf("cannot enable function 1\n"); return EXIT_FAILURE; }
    printf("function 1 ready\n");

    /* ask for the ALP clock so the backplane answers */
    (void)io_wr(1, 0x1000e, 0x28);          /* FORCE_HW_CLKREQ_OFF | ALP_AVAIL_REQ */
    for (int i = 0; i < 100; i++) {
        if (io_rd(1, 0x1000e, &v) == 0 && (v & 0x40)) break;    /* ALP_AVAIL */
        (void)usleep(2000);
    }
    printf("chip clock CSR %02x (%s)\n", v, (v & 0x40) ? "ALP clock available" : "no ALP clock");
    /* as brcmfmac's buscoreprep: force the ALP clock on, no pull-ups from the chip */
    (void)io_wr(1, 0x1000e, 0x21);          /* FORCE_HW_CLKREQ_OFF | FORCE_ALP */
    (void)usleep(1000);
    (void)io_wr(1, 0x1000f, 0x00);

    if (bp_rd32(0x18000000U, &r) != 0) {
        uint8_t b[4] = { 0, 0, 0, 0 };
        printf("CMD53 read of the chip ID register failed, reading it bytewise\n");
        for (unsigned i = 0; i < 4; i++) {
            if (io_rd(1, (uint32_t)i, &b[i]) != 0) {
                printf("could not read the chip ID register\n");
                return EXIT_FAILURE;
            }
        }
        r = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    }
    unsigned id = r & 0xffffU;
    printf("chip ID register %08x: chip %x (%u), revision %u, package %u\n",
           r, id, id, (r >> 16) & 0xfU, (r >> 20) & 0xfU);
    if (id == 0x4345U) printf("This is the CYW43455 (BCM4345).\n");

    sdhc_fini();
    return EXIT_SUCCESS;
}
