#!/bin/sh
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin
export LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib:/lib/dll

# WiFi stack is io-pkt (bwfm0 on the CYW43455 SDIO); it owns /dev/socket.
unset SOCK
exec >> /dev/shmem/wifi.log 2>&1
echo "=== WiFi start ==="
date 2>&1

if [ ! -e /etc/firmware/brcmfmac43455-sdio.bin ]; then
    echo "WiFi: no firmware in /etc/firmware"
    exit 0
fi

if [ ! -e /dev/socket ]; then
    /sbin/io-pkt-v6-hc
    sleep 1
fi

if /bin/mount -T io-pkt -o fwdir=/etc/firmware,conf=/etc/wifi.conf,verbose=1 /lib/dll/devnp-bwfm.so; then
    echo "WiFi: bwfm driver loaded"
else
    echo "WiFi: mount -T io-pkt devnp-bwfm.so failed"
fi

i=0
while [ $i -lt 20 ]; do
    if /sbin/ifconfig.pkt bwfm0 >/dev/null 2>&1; then
        echo "WiFi: bwfm0 present after $i s"
        break
    fi
    sleep 1
    i=$((i+1))
done
/sbin/ifconfig.pkt bwfm0 up
i=0
while [ $i -lt 30 ]; do
    if /sbin/ifconfig.pkt bwfm0 2>/dev/null | grep -q "status: active"; then
        echo "WiFi: joined after $i s"
        break
    fi
    sleep 1
    i=$((i+1))
done
/sbin/ifconfig.pkt bwfm0

# temporary 0.0.0.0 address and broadcast route for DHCP
/sbin/ifconfig.pkt bwfm0 inet 0.0.0.0 netmask 0.0.0.0 broadcast 255.255.255.255 up
/sbin/route.pkt add -host 255.255.255.255 0.0.0.0
rm -f /dev/shmem/dhcp-wifi.env
if /sbin/dhcp-pkt -i bwfm0 -t 25 -f /dev/shmem/dhcp-wifi.env; then
    echo "WiFi: DHCP lease:"
    cat /dev/shmem/dhcp-wifi.env
    . /dev/shmem/dhcp-wifi.env
    /sbin/route.pkt delete default 2>/dev/null
    /sbin/route.pkt delete -host 255.255.255.255 2>/dev/null
    /sbin/ifconfig.pkt bwfm0 inet $DHCP_IP netmask $DHCP_MASK broadcast $DHCP_BCAST up
    if [ -n "$DHCP_ROUTER" ]; then
        /sbin/route.pkt add default $DHCP_ROUTER
    fi
    if [ -n "$DHCP_DNS" ]; then
        : > /dev/shmem/resolv.conf.wifi
        for ns in $DHCP_DNS; do
            echo "nameserver $ns" >> /dev/shmem/resolv.conf.wifi
        done
        cp /dev/shmem/resolv.conf.wifi /dev/shmem/resolv.conf 2>/dev/null
    fi
    /sbin/ifconfig.pkt bwfm0
    # SSH server for the io-pkt (WiFi) stack; ethernet uses io-sock sshd
    /sbin/sshd.pkt -f /etc/ssh/sshd_config
    echo "WiFi: sshd.pkt started rc=$?"
else
    echo "WiFi: DHCP failed"
    /sbin/ifconfig.pkt bwfm0
fi
echo "=== WiFi start done ==="
