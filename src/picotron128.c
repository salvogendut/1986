/* picotron128.c - see picotron128.h. The PTY/TCP transport follows 1983's
 * rs232.c (itself from 1984/1985); the 6551 and modem models are new. */

#if defined(__APPLE__)
#define _DARWIN_C_SOURCE 1
#endif
#define _XOPEN_SOURCE 600   /* posix_openpt, grantpt, unlockpt, ptsname */
#define _DEFAULT_SOURCE     /* glibc: cfmakeraw, getaddrinfo, MSG_NOSIGNAL */
#if defined(__FreeBSD__) || defined(__DragonFly__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define __BSD_VISIBLE 1
#endif

#include "picotron128.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if PICOTRON128_HOST
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <termios.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/stat.h>
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* 6551 status and command bits. */
enum { ST_PE = 0x01, ST_FE = 0x02, ST_OVR = 0x04, ST_RDRF = 0x08, ST_TDRE = 0x10,
       ST_DCD = 0x20, ST_DSR = 0x40, ST_IRQ = 0x80 };
enum { CMD_DTR = 0x01, CMD_RX_IRQ_OFF = 0x02, CMD_TXC = 0x0c, CMD_TX_IRQ = 0x04, CMD_BREAK = 0x0c };

#define POLL_CYCLES 1024u                 /* host I/O about every millisecond */
#define GUARD_CYCLES P128_CLOCK_HZ        /* +++ guard time: one second */

/* ---- rings ----------------------------------------------------------------- */

static size_t ring_count(const P128Ring *r) { return r->head - r->tail; }
static size_t ring_space(const P128Ring *r) { return P128_RING - ring_count(r); }
static bool ring_put(P128Ring *r, u8 b) {
    if (!ring_space(r)) return false;
    r->buf[r->head++ & (P128_RING - 1)] = b;
    return true;
}
static int ring_get(P128Ring *r) {
    if (!ring_count(r)) return -1;
    return r->buf[r->tail++ & (P128_RING - 1)];
}
static void ring_clear(P128Ring *r) { r->head = r->tail = 0; }
static size_t ring_write(P128Ring *r, const u8 *d, size_t n) {
    size_t i = 0;
    while (i < n && ring_put(r, d[i])) ++i;
    return i;
}

static P128Ring *in_ring(Picotron128 *p) { return p->link ? &p->modem_in : &p->db9_in; }
static P128Ring *out_ring(Picotron128 *p) { return p->link ? &p->modem_out : &p->db9_out; }

/* ---- 6551 ------------------------------------------------------------------ */

/* Rates in hundredths of a bit per second: the 6551 table doubled. */
static const u32 rate_cbps[16] = {
    0, 10000, 15000, 21984, 26916, 30000, 60000, 120000, 240000, 360000,
    480000, 720000, 960000, 1440000, 1920000, 3840000
};
static const u32 turbo_bps[4] = { 230400, 115200, 57600, 28800 };

u32 p128_baud(const Picotron128 *p) {
    unsigned n = p->ctrl & 15;
    return n ? rate_cbps[n] / 100 : turbo_bps[p->ectrl & 3];
}

u32 p128_char_cycles(const Picotron128 *p) {
    unsigned n = p->ctrl & 15;
    unsigned bits = 1 + (8 - ((p->ctrl >> 5) & 3)) + ((p->cmd & 0x20) ? 1 : 0) + ((p->ctrl & 0x80) ? 2 : 1);
    u64 cbps = n ? rate_cbps[n] : (u64)turbo_bps[p->ectrl & 3] * 100;
    return (u32)(((u64)bits * P128_CLOCK_HZ * 100 + cbps - 1) / cbps);
}

static bool rx_irq_enabled(const Picotron128 *p) { return (p->cmd & CMD_DTR) && !(p->cmd & CMD_RX_IRQ_OFF); }
static bool tx_irq_enabled(const Picotron128 *p) { return (p->cmd & CMD_DTR) && (p->cmd & CMD_TXC) == CMD_TX_IRQ; }

static void acia_reset(Picotron128 *p) {
    p->cmd = p->ctrl = p->ectrl = 0;
    p->rdr = p->err = p->pending_err = 0;
    p->rdrf = false; p->tdre = true; p->irq = false;
    p->dcd = p->dsr = true;
    p->rx_at = p->tx_at = p->shift_free_at = 0;
}

static void set_dcd(Picotron128 *p, bool asserted) {
    if (p->dcd == asserted) return;
    p->dcd = asserted;
    if (rx_irq_enabled(p)) p->irq = true;
}

static u8 status(const Picotron128 *p) {
    return (u8)(p->err | (p->rdrf ? ST_RDRF : 0) | (p->tdre ? ST_TDRE : 0) |
                (p->dcd ? 0 : ST_DCD) | (p->dsr ? 0 : ST_DSR) | (p->irq ? ST_IRQ : 0));
}

static void acia_transmit(Picotron128 *p, u8 v) {
    if (!(p->cmd & (CMD_DTR | CMD_TXC)) || (p->cmd & CMD_TXC) == CMD_BREAK) return;
    if (ring_put(out_ring(p), v)) p->tx_activity++;
    p->tdre = false;
    u32 ch = p128_char_cycles(p);
    if (p->now >= p->shift_free_at) {       /* idle shifter: the byte moves on at once */
        p->tx_at = p->now + ch / 10 + 1;
        p->shift_free_at = p->now + ch;
    } else {
        p->tx_at = p->shift_free_at;
        p->shift_free_at += ch;
    }
}

static void acia_pace(Picotron128 *p) {
    if (!p->tdre && p->now >= p->tx_at && ring_space(out_ring(p))) {
        p->tdre = true;
        if (tx_irq_enabled(p)) p->irq = true;
    }
    if (!p->rdrf && (p->cmd & CMD_DTR) && p->now >= p->rx_at) {
        int b = ring_get(in_ring(p));
        if (b >= 0) {
            unsigned bits = 8 - ((p->ctrl >> 5) & 3);
            p->rdr = (u8)(b & (0xff >> (8 - bits)));
            p->rdrf = true;
            p->err |= p->pending_err; p->pending_err = 0;
            p->rx_at = p->now + p128_char_cycles(p);
            p->rx_activity++;
            if (rx_irq_enabled(p)) p->irq = true;
        }
    }
}

/* ---- link ------------------------------------------------------------------- */

static void modem_carrier(Picotron128 *p);

static void set_link(Picotron128 *p, u8 link, u8 cts_flow) {
    p->cts_flow = cts_flow ? 1 : 0;
    link = link ? 1 : 0;
    if (link == p->link) return;
    p->link = link;
    ring_clear(in_ring(p));                 /* nothing stale from the other side */
    if (link) modem_carrier(p); else set_dcd(p, true);
}

static u8 link_register(const Picotron128 *p) {
    return (u8)((p->link ? 0x01 : 0) | (p->cts_flow ? 0x02 : 0) | 0x04 | 0x08 |
                (p->connected ? 0x10 : 0) | 0x20);
}

/* ---- modem: output toward the C128 ----------------------------------------- */

enum { MR_OK = 0, MR_CONNECT = 1, MR_NO_CARRIER = 3, MR_ERROR = 4, MR_NO_DIALTONE = 6,
       MR_BUSY = 7, MR_NO_ANSWER = 8, MR_NONE = -1 };

static void say(Picotron128 *p, const char *s) { ring_write(&p->modem_in, (const u8 *)s, strlen(s)); }

static void result(Picotron128 *p, int code) {
    static const char *const words[] = { "OK", "CONNECT", "RING", "NO CARRIER", "ERROR", "",
                                         "NO DIALTONE", "BUSY", "NO ANSWER" };
    if (code == MR_NONE || p->quiet) return;
    char buf[48];
    if (!p->verbose) snprintf(buf, sizeof(buf), "%d\r", code);
    else if (code == MR_CONNECT) snprintf(buf, sizeof(buf), "\r\nCONNECT %u\r\n", (unsigned)p128_baud(p));
    else snprintf(buf, sizeof(buf), "\r\n%s\r\n", words[code]);
    say(p, buf);
}

static void info(Picotron128 *p, const char *s) { say(p, "\r\n"); say(p, s); }

static void modem_carrier(Picotron128 *p) {
    if (p->link) set_dcd(p, p->dcd_follows ? p->connected : true);
}

static void modem_defaults(Picotron128 *p) {
    p->echo = p->verbose = p->telnet = p->dcd_follows = p->dtr_hangup = true;
    p->quiet = false;
}

static void hang_up(Picotron128 *p) {
#if PICOTRON128_HOST
    if (p->sock >= 0) close(p->sock);
#endif
    p->sock = -1;
    p->connecting = p->connected = p->online = false;
    p->plus = 0;
    modem_carrier(p);
}

/* ---- modem: dialling -------------------------------------------------------- */

static int dial(Picotron128 *p, const char *s) {
    while (*s == ' ') ++s;
    if (toupper((unsigned char)*s) == 'T' || toupper((unsigned char)*s) == 'P') ++s;
    while (*s == ' ' || *s == '"') ++s;
    char host[96];
    size_t n = 0;
    while (*s && *s != ':' && *s != ' ' && *s != '"' && n + 1 < sizeof(host)) host[n++] = *s++;
    host[n] = 0;
    while (*s == '"') ++s;
    long port = 23;
    if (*s == ':' || *s == ' ') {
        ++s;
        while (*s == ' ') ++s;
        if (!isdigit((unsigned char)*s)) return MR_ERROR;
        char *end;
        port = strtol(s, &end, 10);
        s = end;
    }
    while (*s == ' ' || *s == '"') ++s;
    if (!host[0] || *s || port < 1 || port > 65535) return MR_ERROR;
    hang_up(p);
#if PICOTRON128_HOST
    char service[8];
    snprintf(service, sizeof(service), "%ld", port);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, service, &hints, &res) != 0 || !res) return MR_NO_ANSWER;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) { freeaddrinfo(res); return MR_NO_DIALTONE; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (rc < 0 && errno != EINPROGRESS) { close(fd); return MR_BUSY; }
    p->sock = fd;
    p->connecting = true;
    p->connect_deadline = p->now + 10ull * P128_CLOCK_HZ;
    return MR_NONE;                          /* CONNECT or BUSY comes from the poll */
#else
    return MR_NO_DIALTONE;
#endif
}

#if PICOTRON128_HOST
static void connected_now(Picotron128 *p) {
    p->connecting = false;
    p->connected = p->online = true;
    p->tn_state = 0;
    memset(p->tn_will, 0, sizeof(p->tn_will)); memset(p->tn_do, 0, sizeof(p->tn_do));
    memset(p->tn_refused_do, 0, sizeof(p->tn_refused_do));
    memset(p->tn_refused_will, 0, sizeof(p->tn_refused_will));
    p->plus = 0;
    p->last_data_at = p->now;
    modem_carrier(p);
    result(p, MR_CONNECT);
}
#endif

/* ---- modem: commands -------------------------------------------------------- */

static unsigned digits(const char **s) {
    unsigned v = 0;
    while (isdigit((unsigned char)**s)) v = v * 10 + (unsigned)(*(*s)++ - '0');
    return v;
}

static bool starts(const char *s, const char *upper) {
    for (; *upper; ++s, ++upper)
        if (toupper((unsigned char)*s) != *upper) return false;
    return true;
}

static int command(Picotron128 *p, const char *s) {
    while (*s == ' ') ++s;
    if (!starts(s, "AT")) return MR_NONE;
    s += 2;
    int r = MR_OK;
    while (*s) {
        char c = (char)toupper((unsigned char)*s++);
        switch (c) {
        case ' ': break;
        case 'D': return dial(p, s);
        case 'E': p->echo = digits(&s) != 0; break;
        case 'V': p->verbose = digits(&s) != 0; break;
        case 'Q': p->quiet = digits(&s) != 0; break;
        case 'H': digits(&s); hang_up(p); break;
        case 'Z': digits(&s); hang_up(p); modem_defaults(p); break;
        case 'O':
            digits(&s);
            if (!p->connected) return MR_NO_CARRIER;
            p->online = true; p->plus = 0; p->last_data_at = p->now;
            return MR_CONNECT;
        case 'I': {
            unsigned n = digits(&s);
            if (n == 0) info(p, "PICOTRON/232/W C128 MODEM (1986 EMULATION)");
            else if (n == 1) info(p, "WIFI UP \"HOST NETWORK\" (EMULATED)");
            else if (n == 2) info(p, "ATDT HOST:PORT ATH ATO +++ ATZ AT&F AT&W AT&V ATE ATV ATQ AT&C AT&D ATNET0/1");
            else return MR_ERROR;
            break;
        }
        case 'S':
            digits(&s);
            if (*s == '=') { ++s; digits(&s); }
            else if (*s == '?') { ++s; info(p, "000"); }
            break;
        case 'X': case 'M': case 'L': case 'B': digits(&s); break;
        case '&': {
            char k = (char)toupper((unsigned char)*s++);
            unsigned n = digits(&s);
            if (k == 'F') modem_defaults(p);
            else if (k == 'C') { if (n > 1) return MR_ERROR; p->dcd_follows = n == 1; modem_carrier(p); }
            else if (k == 'D') { if (n > 3) return MR_ERROR; p->dtr_hangup = n >= 2; }
            else if (k == 'W' || k == 'K') { }
            else if (k == 'V') {
                char buf[64];
                snprintf(buf, sizeof(buf), "E%d V%d Q%d NET%d &C%d &D%d", p->echo, p->verbose, p->quiet,
                         p->telnet, p->dcd_follows, p->dtr_hangup ? 2 : 0);
                info(p, buf);
            } else return MR_ERROR;
            break;
        }
        case 'N':
            if (!starts(s, "ET")) return MR_ERROR;
            s += 2;
            if (*s == '?') { ++s; info(p, p->telnet ? "NET1" : "NET0"); }
            else p->telnet = digits(&s) != 0;
            break;
        case '$':                           /* Wi-Fi set-up: the host network is always joined */
            if (starts(s, "SCAN")) info(p, "-40 WPA  HOST NETWORK (EMULATED)");
            else if (starts(s, "SSID?")) info(p, "WIFI UP \"HOST NETWORK\" (EMULATED)");
            return MR_OK;
        default: return MR_ERROR;
        }
    }
    return r;
}

static void command_byte(Picotron128 *p, u8 b) {
    if (b == '\n') return;
    if (b == '\r') {
        if (p->echo) say(p, "\r");
        p->line[p->line_len] = 0;
        if (p->line_len >= 2) snprintf(p->last, sizeof(p->last), "%s", p->line);
        p->line_len = 0;
        result(p, command(p, p->line));
        return;
    }
    if (b == 8 || b == 20 || b == 127) {
        if (p->line_len) { p->line_len--; if (p->echo) say(p, "\b \b"); }
        return;
    }
    if (b < 32 || p->line_len + 1 >= sizeof(p->line)) return;
    if (p->echo) ring_put(&p->modem_in, b);
    p->line[p->line_len++] = (char)b;
    if (p->line_len == 2 && toupper((unsigned char)p->line[0]) == 'A' && p->line[1] == '/') {
        p->line_len = 0;
        if (p->echo) say(p, "\r");
        result(p, p->last[0] ? command(p, p->last) : MR_ERROR);
    }
}

/* ---- modem: Telnet ----------------------------------------------------------- */

enum { IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240 };
enum { TN_DATA, TN_IAC, TN_OPT, TN_SB, TN_SB_IAC, TN_CR };

#if PICOTRON128_HOST
static bool flag(const u8 *map, u8 o) { return map[o >> 3] & (1u << (o & 7)); }
static void set_flag(u8 *map, u8 o, bool v) {
    if (v) map[o >> 3] |= (u8)(1u << (o & 7)); else map[o >> 3] &= (u8)~(1u << (o & 7));
}

static void tn_send(Picotron128 *p, u8 cmd, u8 opt) {
    u8 m[3] = { IAC, cmd, opt };
    if (p->sock >= 0) (void)send(p->sock, m, 3, MSG_NOSIGNAL);
}

static void tn_option(Picotron128 *p, u8 cmd, u8 o) {
    bool wanted = o == 1 || o == 3;         /* echo, suppress go-ahead */
    if (cmd == WILL) {
        if (wanted) { if (!flag(p->tn_will, o)) { set_flag(p->tn_will, o, true); tn_send(p, DO, o); } }
        else if (!flag(p->tn_refused_will, o)) { set_flag(p->tn_refused_will, o, true); tn_send(p, DONT, o); }
    } else if (cmd == WONT) {
        if (flag(p->tn_will, o)) { set_flag(p->tn_will, o, false); tn_send(p, DONT, o); }
    } else if (cmd == DO) {
        if (o == 3) { if (!flag(p->tn_do, o)) { set_flag(p->tn_do, o, true); tn_send(p, WILL, o); } }
        else if (!flag(p->tn_refused_do, o)) { set_flag(p->tn_refused_do, o, true); tn_send(p, WONT, o); }
    } else if (cmd == DONT) {
        if (flag(p->tn_do, o)) { set_flag(p->tn_do, o, false); tn_send(p, WONT, o); }
    }
}

/* Server bytes -> C128 bytes; returns how many were kept. */
static size_t tn_filter(Picotron128 *p, u8 *d, size_t n) {
    size_t out = 0;
    for (size_t i = 0; i < n; ++i) {
        u8 b = d[i];
        switch (p->tn_state) {
        case TN_CR:
            p->tn_state = TN_DATA;
            if (b == 0) break;
            /* fall through */
        case TN_DATA:
            if (b == IAC) p->tn_state = TN_IAC;
            else { d[out++] = b; if (b == '\r') p->tn_state = TN_CR; }
            break;
        case TN_IAC:
            if (b == IAC) { d[out++] = IAC; p->tn_state = TN_DATA; }
            else if (b >= WILL && b <= DONT) { p->tn_cmd = b; p->tn_state = TN_OPT; }
            else p->tn_state = b == SB ? TN_SB : TN_DATA;
            break;
        case TN_OPT: tn_option(p, p->tn_cmd, b); p->tn_state = TN_DATA; break;
        case TN_SB: if (b == IAC) p->tn_state = TN_SB_IAC; break;
        case TN_SB_IAC: p->tn_state = b == SE ? TN_DATA : TN_SB; break;
        }
    }
    return out;
}
#endif

/* ---- modem: service ---------------------------------------------------------- */

static void modem_poll(Picotron128 *p) {
    bool dtr = p->cmd & CMD_DTR;
    if (p->link && p->last_dtr && !dtr && p->dtr_hangup && (p->connected || p->connecting)) {
        hang_up(p);
        result(p, MR_NO_CARRIER);
    }
    p->last_dtr = dtr;
#if PICOTRON128_HOST
    if (p->connecting) {
        struct pollfd pf = { p->sock, POLLOUT, 0 };
        int err = 0;
        socklen_t len = sizeof(err);
        if (poll(&pf, 1, 0) > 0) {
            getsockopt(p->sock, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err) { hang_up(p); result(p, MR_BUSY); }
            else connected_now(p);
        } else if (p->now >= p->connect_deadline) {
            hang_up(p); result(p, MR_NO_ANSWER);
        }
        return;
    }
    if (!p->connected) goto commands;
    if (p->online && p->link) {
        /* Server -> C128, as far as the ring has room. */
        u8 buf[512];
        size_t room = ring_space(&p->modem_in);
        if (room > sizeof(buf)) room = sizeof(buf);
        ssize_t n = room ? recv(p->sock, buf, room, 0) : -1;
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR && room)) {
            hang_up(p);
            result(p, MR_NO_CARRIER);
            return;
        }
        if (n > 0) {
            size_t keep = p->telnet ? tn_filter(p, buf, (size_t)n) : (size_t)n;
            ring_write(&p->modem_in, buf, keep);
        }
        /* C128 -> server, watching for +++. */
        size_t k = 0;
        int c;
        while (k + 2 <= sizeof(buf) && (c = ring_get(&p->modem_out)) >= 0) {
            bool guard = p->plus ? p->now - p->plus_at < GUARD_CYCLES : p->now - p->last_data_at >= GUARD_CYCLES;
            if (c == '+' && p->plus < 3 && guard) { p->plus++; p->plus_at = p->now; }
            else p->plus = 0;
            p->last_data_at = p->now;
            buf[k++] = (u8)c;
            if (c == IAC && p->telnet) buf[k++] = IAC;
        }
        if (k && send(p->sock, buf, k, MSG_NOSIGNAL) < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            hang_up(p);
            result(p, MR_NO_CARRIER);
            return;
        }
        if (p->plus == 3 && p->now - p->plus_at >= GUARD_CYCLES) {
            p->plus = 0; p->online = false;
            result(p, MR_OK);
        }
        return;
    }
    if (!p->online) {                       /* command mode: notice a remote hang-up */
        u8 b;
        ssize_t n = recv(p->sock, &b, 1, MSG_PEEK);
        if (n == 0) { hang_up(p); if (p->link) result(p, MR_NO_CARRIER); }
    }
commands:
#endif
    if (!p->link || p->online) return;
    for (int budget = 64; budget; --budget) {
        int c = ring_get(&p->modem_out);
        if (c < 0) break;
        command_byte(p, (u8)c);
        if (p->online || p->connecting) break;
    }
}

/* ---- DB9 host end ------------------------------------------------------------ */

#if PICOTRON128_HOST
static void close_fd(int *fd) { if (*fd >= 0) { close(*fd); *fd = -1; } }

static bool open_pty(Picotron128 *p, const char *link) {
    int fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return false;
    if (grantpt(fd) < 0 || unlockpt(fd) < 0 || !ptsname(fd)) { close(fd); return false; }
    snprintf(p->pty_slave, sizeof(p->pty_slave), "%s", ptsname(fd));
    int sfd = open(p->pty_slave, O_RDWR | O_NOCTTY);
    if (sfd >= 0) {                         /* raw line discipline for later opens */
        struct termios tio;
        if (tcgetattr(sfd, &tio) == 0) {
            cfmakeraw(&tio);
            tio.c_cflag |= CS8 | CREAD | CLOCAL;
            tcsetattr(sfd, TCSANOW, &tio);
        }
        close(sfd);
    }
    p->pty_master = fd;
    p->pty_link[0] = 0;
    if (link && link[0]) {
        /* Replace only a stale symlink: never delete a file or directory a
         * mistyped picotron_pty_link happens to name. */
        struct stat st;
        if (lstat(link, &st) == 0 && S_ISLNK(st.st_mode)) unlink(link);
        if (symlink(p->pty_slave, link) == 0) snprintf(p->pty_link, sizeof(p->pty_link), "%s", link);
        else fprintf(stderr, "picotron128: could not create the PTY alias %s (left untouched)\n", link);
    }
    if (p->pty_link[0]) fprintf(stderr, "picotron128: DB9 on PTY %s (alias %s)\n", p->pty_slave, p->pty_link);
    else fprintf(stderr, "picotron128: DB9 on PTY %s\n", p->pty_slave);
    return true;
}

static bool open_listener(Picotron128 *p, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons((unsigned short)port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0 || listen(fd, 1) < 0) { close(fd); return false; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    p->tcp_listen = fd;
    p->tcp_port = port;
    fprintf(stderr, "picotron128: DB9 on localhost:%d\n", port);
    return true;
}

static void db9_poll(Picotron128 *p) {
    int fd = -1;
    if (p->db9_backend == P128_DB9_PTY) fd = p->pty_master;
    else if (p->db9_backend == P128_DB9_TCP) {
        if (p->tcp_client < 0 && p->tcp_listen >= 0) {
            int c = accept(p->tcp_listen, NULL, NULL);
            if (c >= 0) {
                fcntl(c, F_SETFL, fcntl(c, F_GETFL, 0) | O_NONBLOCK);
                int one = 1;
                setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                p->tcp_client = c;
            }
        }
        fd = p->tcp_client;
    }
    if (fd < 0) return;
    u8 buf[512];
    size_t room = ring_space(&p->db9_in);
    if (room > sizeof(buf)) room = sizeof(buf);
    ssize_t n = room ? read(fd, buf, room) : -1;
    if (n > 0) ring_write(&p->db9_in, buf, (size_t)n);
    bool gone = n == 0 && p->db9_backend == P128_DB9_TCP;
    size_t k = 0;
    while (k < sizeof(buf) && ring_count(&p->db9_out)) buf[k++] = (u8)ring_get(&p->db9_out);
    if (k) {
        ssize_t w = p->db9_backend == P128_DB9_TCP ? send(fd, buf, k, MSG_NOSIGNAL) : write(fd, buf, k);
        if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK && p->db9_backend == P128_DB9_TCP) gone = true;
    }
    if (gone) close_fd(&p->tcp_client);
}
#endif

const char *p128_db9_device(const Picotron128 *p) {
    static char buf[32];
    if (p->db9_backend == P128_DB9_PTY) return p->pty_link[0] ? p->pty_link : p->pty_slave;
    if (p->db9_backend == P128_DB9_TCP) { snprintf(buf, sizeof(buf), "localhost:%d", p->tcp_port); return buf; }
    return "";
}

size_t p128_far_write(Picotron128 *p, const u8 *d, size_t n) { return ring_write(&p->db9_in, d, n); }

size_t p128_far_read(Picotron128 *p, u8 *d, size_t n) {
    size_t i = 0;
    int c;
    while (i < n && (c = ring_get(&p->db9_out)) >= 0) d[i++] = (u8)c;
    return i;
}

/* ---- lifecycle and bus ------------------------------------------------------- */

void p128_init(Picotron128 *p) {
    memset(p, 0, sizeof(*p));
    p->pty_master = p->tcp_listen = p->tcp_client = p->sock = -1;
    p->base = 0xDE00;
    modem_defaults(p);
    acia_reset(p);
}

void p128_shutdown(Picotron128 *p) {
    hang_up(p);
#if PICOTRON128_HOST
    close_fd(&p->pty_master);
    close_fd(&p->tcp_client);
    close_fd(&p->tcp_listen);
    if (p->pty_link[0]) {                    /* only if it is still our alias */
        char target[sizeof(p->pty_slave)];
        ssize_t n = readlink(p->pty_link, target, sizeof(target) - 1);
        if (n > 0) {
            target[n] = 0;
            if (!strcmp(target, p->pty_slave)) unlink(p->pty_link);
        }
    }
#endif
    p->pty_link[0] = 0;
    p->db9_backend = P128_DB9_DETACHED;
}

void p128_configure(Picotron128 *p, bool present, u8 page, bool use_irq, u8 link_default,
                    const char *backend, int tcp_port, const char *pty_link) {
    p128_shutdown(p);
    p128_init(p);
    p->present = present;
    p->base = page == 0xDF ? 0xDF00 : 0xDE00;
    p->use_irq = use_irq;
    p->link_default = link_default ? 1 : 0;
    p->link = p->link_default;
    if (!present) return;
#if PICOTRON128_HOST
    signal(SIGPIPE, SIG_IGN);
    if (backend && !strcmp(backend, "tcp")) {
        if (open_listener(p, tcp_port)) p->db9_backend = P128_DB9_TCP;
    } else if (backend && !strcmp(backend, "pty")) {
        if (open_pty(p, pty_link)) p->db9_backend = P128_DB9_PTY;
    }
#else
    (void)backend; (void)tcp_port; (void)pty_link;
#endif
}

void p128_reset(Picotron128 *p) {
    acia_reset(p);
    hang_up(p);
    modem_defaults(p);
    p->line_len = 0;
    ring_clear(&p->db9_in); ring_clear(&p->modem_in); ring_clear(&p->modem_out);
    p->link = 0xff;                         /* force set_link to apply */
    set_link(p, p->link_default, p->cts_default);
    p->now = p->next_poll = 0;
    p->last_dtr = false;
}

bool p128_decodes(const Picotron128 *p, u16 addr) { return p->present && (addr & 0xFF00) == p->base; }

u8 p128_peek(const Picotron128 *p, u16 addr) {
    switch (addr & 7) {
    case 0: return p->rdr;
    case 1: return status(p);
    case 2: return p->cmd;
    case 3: return p->ctrl;
    case 4: return link_register(p);
    case 5: return 'P';
    case 6: return 'T';
    default: return (u8)(p->ectrl | ((p->ctrl & 15) == 0 ? 0x04 : 0));
    }
}

u8 p128_read(Picotron128 *p, u16 addr) {
    u8 v = p128_peek(p, addr);
    if ((addr & 7) == 0) { p->rdrf = false; p->err = 0; }
    else if ((addr & 7) == 1) p->irq = false;
    return v;
}

void p128_write(Picotron128 *p, u16 addr, u8 v) {
    switch (addr & 7) {
    case 0: acia_transmit(p, v); break;
    case 1: p->err &= (u8)~ST_OVR; p->cmd &= 0xe0; p->irq = false; break;
    case 2: {
        bool tx_was = tx_irq_enabled(p), rx_was = rx_irq_enabled(p);
        p->cmd = v;
        if (tx_irq_enabled(p) && !tx_was && p->tdre) p->irq = true;
        if (rx_irq_enabled(p) && !rx_was && p->rdrf) p->irq = true;
        break;
    }
    case 3: p->ctrl = v; break;
    case 4:
        set_link(p, v & 1, (v >> 1) & 1);
        if (v & 0x80) { p->link_default = p->link; p->cts_default = p->cts_flow; p->save_requested = true; }
        break;
    case 7: if ((p->ctrl & 15) == 0) p->ectrl = v & 3; break;
    default: break;
    }
}

void p128_clock(Picotron128 *p, u64 bus_cycles) {
    p->now = bus_cycles;
    acia_pace(p);
    if (p->now < p->next_poll) return;
    p->next_poll = p->now + POLL_CYCLES;
#if PICOTRON128_HOST
    db9_poll(p);
#endif
    modem_poll(p);
}

bool p128_irq(const Picotron128 *p) { return p->present && p->irq; }
