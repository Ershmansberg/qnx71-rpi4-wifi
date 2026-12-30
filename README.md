# QNX 7.1 Raspberry Pi 4 WiFi Driver (BCM43455 SDIO, io-pkt)

WiFi driver for the Broadcom BCM43455 (CYW43455) SDIO chip soldered on the
Raspberry Pi 4 (BCM2711), built for QNX Neutrino 7.1 (`aarch64le`) and the QNX
`io-pkt` network stack. The package contains the NetBSD `bwfm(4)` driver with a
polled BCM2711 SDHCI host, firmware loader/probe utilities, a small DHCP client
for io-pkt, and example integration scripts. It is designed to run alongside
the stock QNX 7.1 `io-sock` Ethernet stack (io-sock on `/alt`, io-pkt on
`/dev/socket`).

QNX SDK binaries, headers, firmware, logs and prebuilt artifacts are not
included.

## Files

- `src/sdhc.c`, `src/sdhc.h` — polled SDHCI host for the Arasan SDIO controller
  at `0xfe300000`, GPIO34–39 ALT3, WL_ON expgpio 1, clock setup and PIO
  transfers.
- `src/wifi-probe.c` — SDIO/CYW43455 probe utility.
- `src/wifi-fwload.c`, `src/bwfm_chip.c`, `src/fwcompat.h` — CYW43455 firmware
  load tool and compatibility layer.
- `src/dhcp-pkt.c` — minimal DHCP client for the io-pkt `bwfm0` interface.
- `src/bwfm/` — NetBSD `bwfm` sources and QNX io-pkt glue (`if_bwfm_qnx.c`,
  `bwfm_qnx.c`, `bwfm_qnx.h`, headers).
- `scripts/wifi_start.sh` — example WiFi bring-up (load driver, join, DHCP,
  DHCP-pkt, interface/route configuration, `sshd.pkt`).
- `scripts/net_start.sh`, `scripts/dhclient-script` — example Ethernet/io-sock
  coexistence setup (`SOCK=/alt`, `-o prefix=/alt`).
- `wifi.conf.example` — configuration template; real `wifi.conf` is private.
- `build-wifi.ps1` — standalone build script.
- `LICENSE`, `NOTICE` — Apache-2.0 license and provenance notes.

## Build

Requirements:
- QNX SDP 7.1 host tools (`aarch64-unknown-nto-qnx7.1.0-gcc`) and QNX 7.1
  `aarch64le` target headers/libraries (`io-pkt` headers, `libnetdrvrS.a`,
  `libdrvrS.a`, `libcacheS.a`, `libsocket` for `dhcp-pkt`);
- PowerShell 5+.

```powershell
.\build-wifi.ps1 -HostRoot C:\qnx710 -TargetRoot C:\qnx710\target\qnx7
```

`HostRoot` can be the SDP root (`C:\qnx710`) or its host directory; `TargetRoot`
can be the `target\qnx7` directory (the script also accepts its parent).
Environment variables `QNX710_HOST_ROOT` / `QNX710_TARGET_ROOT` are used when
arguments are omitted.

Outputs in `out/`: `devnp-bwfm.so`, `wifi-probe`, `wifi-fwload`, `dhcp-pkt`
(logs in `out/logs/`; `out/` is gitignored).

## Firmware and configuration

Firmware is not included. Provide the three BCM43455 files from your
Broadcom/Raspberry Pi firmware package (for example the `linux-firmware`
`brcm/brcmfmac43455-sdio.*` files):

- `/etc/firmware/brcmfmac43455-sdio.bin`
- `/etc/firmware/brcmfmac43455-sdio.txt`
- `/etc/firmware/brcmfmac43455-sdio.clm_blob`

Copy `wifi.conf.example` to `/etc/wifi.conf` (mode 0600) and fill in your WPA2
SSID/passphrase. WPA2 is handled by the `bwfm` firmware supplicant through the
driver option `conf=<path>`.

## Usage on QNX 7.1

1. Make sure `io-pkt-v6-hc` and io-pkt user tools are present in your IFS. The
   example scripts expect io-pkt tools as `ifconfig.pkt`, `route.pkt`,
   `sshd.pkt` and the compiled `dhcp-pkt` (rename/copy from your QNX SDP
   `io-pkt`/`sshd` binaries as needed); Ethernet stays on `io-sock` with
   `-o prefix=/alt` and `SOCK=/alt`.
2. Copy the built artifacts to the board (for example `/lib/dll/devnp-bwfm.so`,
   `/sbin/...`).
3. Load the driver:

```sh
mount -T io-pkt -o fwdir=/etc/firmware,conf=/etc/wifi.conf,verbose=1 \
    /lib/dll/devnp-bwfm.so
ifconfig.pkt bwfm0 up
```

4. Run DHCP on `bwfm0` and start `sshd.pkt` as shown in `scripts/wifi_start.sh`,
   or adapt the script paths to your image. Do not create `/alt/dev/socket`
   manually; io-sock creates it under the `/alt` prefix.

## Verified configuration

Tested on Raspberry Pi 4 running QNX Neutrino 7.1 (`aarch64le`):
- BCM43455 chip ID `0x15264345`, firmware `7.45.234`;
- SDHCI `0xfe300000`, IRQ 158, GPIO34–39 ALT3, 250 MHz base clock, PIO;
- WPA2 join, DHCP lease, PC ping and SSH over WiFi while Ethernet/io-sock SSH
  remains active;
- TCP/SSH traffic and ICMP ping over the WiFi address.

Hardware notes: the WiFi chip is on `mmcnr@7e300000`; no DMA is used (PIO
only). Keep the WiFi SDIO controller and the SD card controller (emmc2,
`0xfe340000`) separate.

## License

Apache License 2.0 (`LICENSE`). Portions and third-party notices are described
in `NOTICE`; NetBSD/OpenBSD `bwfm` files retain their original ISC/BSD headers.
