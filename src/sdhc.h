/*
 * Polled SDIO host for the BCM2711 (Raspberry Pi 4) Arasan SDHCI controller
 * (mmcnr@7e300000, physical 0xfe300000, IRQ 158).
 *
 * Adapted from the BCM2712 wifi-fwload sdhc.c of the Raspberry Pi 5 BSP.
 */
#ifndef SDHC_H
#define SDHC_H

#include <stdint.h>
#include <stddef.h>

extern int sdhc_verbose;
extern int sdhc_1v8;          /* set before sdhc_init(): 1.8 V signalling in the host */
extern int sdhc_1bit;         /* set before sdhc_init(): stay on a 1-bit bus */
extern int sdhc_power_cycle;  /* set before sdhc_init(): toggle WL_ON (expgpio 1) */
extern int sdhc_pio;          /* 1 (default): polled PIO data port; 0: ADMA2 */
extern uint32_t sdhc_baseclk_hz;

/* Map the controller, power up the chip, enumerate the SDIO card, 4-bit bus, hz clock. 0 = ok */
int sdhc_init(uint32_t hz);
void sdhc_fini(void);

/* BCM2711 WiFi pinmux / power (also called from sdhc_init()) */
int bcm2711_gpio_sdio_init(int verbose);
int bcm2711_wifi_power(int verbose, int cycle);

int sdio_read_1(unsigned fn, uint32_t addr, uint8_t *val);
int sdio_write_1(unsigned fn, uint32_t addr, uint8_t val);
int sdio_set_blocklen(unsigned fn, unsigned len);
int sdio_function_enable(unsigned fn);
int sdio_function_disable(unsigned fn);

/* CMD53. incr: the register address increases (memory) or stays (FIFO) */
int sdio_read_ext(unsigned fn, uint32_t addr, void *buf, size_t len, int incr);
int sdio_write_ext(unsigned fn, uint32_t addr, const void *buf, size_t len, int incr);

uint64_t sdhc_now_ms(void);

#endif
