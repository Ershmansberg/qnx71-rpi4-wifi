/*
 * Minimal DHCP client for QNX io-pkt (bcmsdh/bwfm0) on QNX 7.1.
 * Uses SO_BINDTODEVICE + UDP broadcast; prints the lease as shell variables.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <ifaddrs.h>

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68

struct dhcp_msg {
    uint8_t  op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint32_t ciaddr, yiaddr, siaddr, giaddr;
    uint8_t  chaddr[16];
    uint8_t  sname[64];
    uint8_t  file[128];
    uint32_t magic;
    uint8_t  options[308];
} __attribute__((packed));

#define DHCP_MAGIC 0x63825363U

static int verbose;
static unsigned char mac[6];
static int got_mac;

static uint32_t ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static int get_mac(const char *iface)
{
    struct ifaddrs *ifa, *p;
    int ret = -1;
    if (getifaddrs(&ifa) != 0) {
        perror("getifaddrs");
        return -1;
    }
    for (p = ifa; p != NULL; p = p->ifa_next) {
        if (p->ifa_name == NULL || strcmp(p->ifa_name, iface) != 0)
            continue;
        if (p->ifa_addr != NULL && p->ifa_addr->sa_family == AF_LINK) {
            struct sockaddr_dl *sdl = (struct sockaddr_dl *)p->ifa_addr;
            if (sdl->sdl_alen >= 6) {
                memcpy(mac, LLADDR(sdl), 6);
                got_mac = 1;
                ret = 0;
                break;
            }
        }
    }
    freeifaddrs(ifa);
    return ret;
}

static size_t opt_put(uint8_t *opt, size_t pos, uint8_t type, uint8_t len, const void *data)
{
    opt[pos++] = type;
    opt[pos++] = len;
    if (len)
        memcpy(opt + pos, data, len);
    return pos + len;
}

static size_t build_msg(struct dhcp_msg *m, uint32_t xid, uint8_t msgtype,
                        uint32_t req_ip, uint32_t server_id, const char *host)
{
    static const uint8_t params[] = { 1, 3, 6, 12, 15, 28, 51, 54, 58, 59 };
    size_t pos = 0;

    memset(m, 0, sizeof(*m));
    m->op = 1;
    m->htype = 1;
    m->hlen = 6;
    m->xid = xid;
    m->flags = htons(0x8000);          /* broadcast replies */
    memcpy(m->chaddr, mac, 6);
    m->magic = htonl(DHCP_MAGIC);

    pos = opt_put(m->options, pos, 53, 1, &msgtype);
    if (req_ip)
        pos = opt_put(m->options, pos, 50, 4, &req_ip);
    if (server_id)
        pos = opt_put(m->options, pos, 54, 4, &server_id);
    if (host && *host)
        pos = opt_put(m->options, pos, 12, (uint8_t)strlen(host), host);
    pos = opt_put(m->options, pos, 55, sizeof(params), params);
    m->options[pos++] = 0xff;
    if (pos < 60) {
        memset(m->options + pos, 0, 60 - pos);
        pos = 60;
    }
    return 240 + pos;
}

struct lease {
    uint32_t ip, mask, router, dns[4], server_id, lease;
    int ndns;
    uint8_t msgtype;
};

static int parse_msg(const uint8_t *buf, size_t len, uint32_t xid, struct lease *l)
{
    const struct dhcp_msg *m = (const struct dhcp_msg *)buf;
    size_t i;
    uint8_t have_type = 0;

    if (len < 240 || m->op != 2 || m->xid != xid || ntohl(m->magic) != DHCP_MAGIC)
        return 0;
    if (memcmp(m->chaddr, mac, 6) != 0)
        return 0;
    memset(l, 0, sizeof(*l));
    l->ip = m->yiaddr;
    i = 240;
    while (i < len) {
        uint8_t t = buf[i++];
        uint8_t olen;
        if (t == 0)
            continue;
        if (t == 255)
            break;
        if (i >= len)
            break;
        olen = buf[i++];
        if (i + olen > len)
            break;
        switch (t) {
        case 53:
            if (olen == 1) { l->msgtype = buf[i]; have_type = 1; }
            break;
        case 54:
            if (olen == 4) memcpy(&l->server_id, buf + i, 4);
            break;
        case 1:
            if (olen == 4) memcpy(&l->mask, buf + i, 4);
            break;
        case 3:
            if (olen >= 4) memcpy(&l->router, buf + i, 4);
            break;
        case 6:
            for (size_t k = 0; k + 4 <= olen && l->ndns < 4; k += 4)
                memcpy(&l->dns[l->ndns++], buf + i + k, 4);
            break;
        case 51:
            if (olen == 4) memcpy(&l->lease, buf + i, 4);
            break;
        default:
            break;
        }
        i += olen;
    }
    return have_type;
}

static void fmt_ip(uint32_t addr, char *buf, size_t sz)
{
    struct in_addr a;
    a.s_addr = addr;
    if (inet_ntop(AF_INET, &a, buf, (socklen_t)sz) == NULL)
        snprintf(buf, sz, "0.0.0.0");
}

int main(int argc, char **argv)
{
    const char *iface = "bwfm0";
    const char *host = "qnx-rpi4";
    const char *envfile = NULL;
    int timeout_s = 30;
    int opt;
    int fd;
    int one = 1;
    struct sockaddr_in local, bcast;
    uint32_t xid;
    uint32_t start, last_send;
    int state = 0; /* 0 discovering, 1 requesting */
    uint32_t offered_ip = 0, server_id = 0;
    struct lease lease;
    uint8_t buf[1500];
    int done = 0;

    while ((opt = getopt(argc, argv, "i:t:h:f:v")) != -1) {
        switch (opt) {
        case 'i': iface = optarg; break;
        case 't': timeout_s = atoi(optarg); break;
        case 'h': host = optarg; break;
        case 'f': envfile = optarg; break;
        case 'v': verbose++; break;
        default: return 2;
        }
    }
    if (get_mac(iface) != 0) {
        fprintf(stderr, "dhcp-pkt: cannot get MAC of %s\n", iface);
        return 1;
    }
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        perror("socket");
        return 1;
    }
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface, (socklen_t)(strlen(iface) + 1)) != 0) {
        if (verbose) perror("SO_BINDTODEVICE");
    }
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_port = htons(DHCP_CLIENT_PORT);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&local, sizeof(local)) != 0) {
        perror("bind");
        close(fd);
        return 1;
    }
    memset(&bcast, 0, sizeof(bcast));
    bcast.sin_family = AF_INET;
    bcast.sin_port = htons(DHCP_SERVER_PORT);
    bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);

    xid = (uint32_t)time(NULL) ^ ((uint32_t)getpid() << 16) ^
          ((uint32_t)mac[2] << 24) ^ ((uint32_t)mac[3] << 16) ^
          ((uint32_t)mac[4] << 8) ^ mac[5];
    if (xid == 0) xid = 0x12345678;

    start = ms_now();
    last_send = start - 5000;

    while (!done && (int)(ms_now() - start) < timeout_s * 1000) {
        uint32_t now = ms_now();
        if ((int)(now - last_send) >= 2500) {
            size_t n;
            if (state == 0) {
                n = build_msg((struct dhcp_msg *)buf, xid, 1, 0, 0, host);
                if (verbose) fprintf(stderr, "dhcp-pkt: send DISCOVER\n");
            } else {
                n = build_msg((struct dhcp_msg *)buf, xid, 3, offered_ip, server_id, host);
                if (verbose) fprintf(stderr, "dhcp-pkt: send REQUEST\n");
            }
            if (sendto(fd, buf, n, 0, (struct sockaddr *)&bcast, sizeof(bcast)) < 0) {
                if (verbose) perror("sendto");
            }
            last_send = now;
        }
        {
            fd_set rfds;
            struct timeval tv = { 0, 100000 };
            int r;
            FD_ZERO(&rfds);
            FD_SET(fd, &rfds);
            r = select(fd + 1, &rfds, NULL, NULL, &tv);
            if (r > 0) {
                ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, NULL, NULL);
                if (n > 0 && parse_msg(buf, (size_t)n, xid, &lease)) {
                    if (verbose)
                        fprintf(stderr, "dhcp-pkt: got msg type %u ip %08x\n",
                                lease.msgtype, ntohl(lease.ip));
                    if (state == 0 && lease.msgtype == 2) {
                        offered_ip = lease.ip;
                        server_id = lease.server_id;
                        state = 1;
                        last_send = ms_now() - 5000;
                    } else if (state == 1 && lease.msgtype == 5) {
                        done = 1;
                    } else if (state == 1 && lease.msgtype == 6) {
                        state = 0;
                        offered_ip = server_id = 0;
                        last_send = ms_now() - 5000;
                    }
                }
            }
        }
    }
    close(fd);
    if (!done) {
        fprintf(stderr, "dhcp-pkt: timeout (%d s)\n", timeout_s);
        return 1;
    }
    {
        char ip[32], mask[32], bcast[32], router[32], dns[128] = "";
        char line[512];
        FILE *f = stdout;
        size_t k;
        uint32_t maskv = lease.mask ? lease.mask : htonl(0xffffff00U);
        uint32_t bcastv = lease.ip | ~maskv;
        fmt_ip(lease.ip, ip, sizeof(ip));
        fmt_ip(maskv, mask, sizeof(mask));
        fmt_ip(bcastv, bcast, sizeof(bcast));
        fmt_ip(lease.router, router, sizeof(router));
        for (k = 0; k < (size_t)lease.ndns; k++) {
            char d[32];
            fmt_ip(lease.dns[k], d, sizeof(d));
            if (k) strncat(dns, " ", sizeof(dns) - strlen(dns) - 1);
            strncat(dns, d, sizeof(dns) - strlen(dns) - 1);
        }
        if (envfile) {
            f = fopen(envfile, "w");
            if (!f) f = stdout;
        }
        fprintf(f, "DHCP_IP=%s\n", ip);
        fprintf(f, "DHCP_MASK=%s\n", mask);
        fprintf(f, "DHCP_BCAST=%s\n", bcast);
        fprintf(f, "DHCP_ROUTER=%s\n", router);
        fprintf(f, "DHCP_DNS=\"%s\"\n", dns);
        fprintf(f, "DHCP_LEASE=%u\n", (unsigned)ntohl(lease.lease));
        snprintf(line, sizeof(line), "DHCP_IP=%s MASK=%s ROUTER=%s DNS=%s LEASE=%u\n",
                 ip, mask, router, dns, (unsigned)ntohl(lease.lease));
        if (verbose) fputs(line, stderr);
        if (f != stdout) fclose(f);
        if (envfile) {
            /* also print for callers that capture stdout */
            printf("DHCP_IP=%s\nDHCP_MASK=%s\nDHCP_BCAST=%s\nDHCP_ROUTER=%s\nDHCP_DNS=\"%s\"\nDHCP_LEASE=%u\n",
                   ip, mask, bcast, router, dns, (unsigned)ntohl(lease.lease));
        }
    }
    return 0;
}
