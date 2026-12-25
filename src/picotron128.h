/* picotron128 - the PICOTRON/232/W C128 expansion-port card.
 *
 * The card presents a SwiftLink/Turbo232-compatible 6551 ACIA in the I/O1
 * page ($DE00) or the I/O2 page ($DF00), mirrored every 8 bytes:
 *
 *   +0..+3  6551 data, status (write: programmed reset), command, control
 *   +4      PICOTRON link: write bit 0 = line (0 DB9, 1 Wi-Fi modem),
 *           bit 1 = DB9 CTS flow, bit 7 = also keep both for power-on.
 *           Read bit 0 link, 1 CTS flow, 2 Wi-Fi board, 3 Wi-Fi up,
 *           4 modem online, 5 DB9 CTS asserted.
 *   +5, +6  signature 'P' 'T'
 *   +7      Turbo232 enhanced speed register
 *
 * The SwiftLink's 3.6864 MHz crystal doubles every 6551 rate (control 1111 =
 * 38400 bps); control 0000 selects the Turbo232 enhanced speed register
 * (57600/115200/230400). Received bytes reach the C128 no faster than one per
 * character time, and TDRE stays clear for one character time per byte, as
 * on the real card's firmware. The interrupt goes to /NMI (SwiftLink) or
 * /IRQ.
 *
 * Host side: the DB9 ends in a host PTY or a localhost TCP listener, as the
 * sibling emulators' serial ports do. The Wi-Fi modem is a Hayes command set
 * whose ATDT host:port opens a real TCP connection from the host. Both need
 * POSIX sockets/PTYs; elsewhere the card is present but its far ends are
 * detached (the test hooks still work).
 */
#pragma once

#include "types.h"
#include <stdbool.h>
#include <stddef.h>

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__EMSCRIPTEN__)
#define PICOTRON128_HOST 1
#else
#define PICOTRON128_HOST 0
#endif

#define P128_RING 8192u                    /* power of two */
#define P128_CLOCK_HZ 985248u              /* PAL bus clock: the card's time base */

typedef struct {
    u8 buf[P128_RING];
    size_t head, tail;                     /* free-running */
} P128Ring;

typedef enum { P128_LINK_DB9 = 0, P128_LINK_MODEM = 1 } P128Link;
typedef enum { P128_DB9_DETACHED = 0, P128_DB9_PTY, P128_DB9_TCP } P128Db9Backend;

typedef struct {
    /* --- 6551 --- */
    u8 cmd, ctrl, ectrl, rdr, err, pending_err;
    bool rdrf, tdre, irq, dcd, dsr;
    u64 rx_at, tx_at, shift_free_at;       /* bus cycles */

    /* --- card --- */
    bool present;
    u16 base;                              /* 0xDE00 or 0xDF00 */
    bool use_irq;                          /* false: /NMI */
    u8 link, cts_flow;                     /* now */
    u8 link_default, cts_default;          /* after RESET; bit-7 writes update it */
    bool save_requested;                   /* the host should store link_default */
    u64 now, next_poll;
    P128Ring db9_in, db9_out;              /* in: toward the C128 */
    P128Ring modem_in, modem_out;
    unsigned rx_activity, tx_activity;

    /* --- DB9 host end --- */
    P128Db9Backend db9_backend;
    int pty_master, tcp_listen, tcp_client, tcp_port;
    char pty_slave[64], pty_link[96];

    /* --- Wi-Fi modem --- */
    int sock;                              /* -1 when no connection */
    bool connecting, connected, online, last_dtr;
    u64 connect_deadline;
    bool echo, verbose, quiet, telnet, dcd_follows, dtr_hangup;
    char line[128], last[128];
    unsigned line_len;
    int plus;                              /* +++ escape progress */
    u64 plus_at, last_data_at;
    u8 tn_state, tn_cmd;
    u8 tn_will[32], tn_do[32], tn_refused_do[32], tn_refused_will[32];
} Picotron128;

/* Lifecycle. `page` is 0xDE or 0xDF; `backend` "pty", "tcp" or NULL
 * (detached far end, used by the tests). */
void p128_init(Picotron128 *p);
void p128_configure(Picotron128 *p, bool present, u8 page, bool use_irq,
                    u8 link_default, const char *backend, int tcp_port,
                    const char *pty_link);
void p128_shutdown(Picotron128 *p);
void p128_reset(Picotron128 *p);           /* C128 RESET; bus clock restarts at 0 */

/* Bus. */
bool p128_decodes(const Picotron128 *p, u16 addr);
u8   p128_read(Picotron128 *p, u16 addr);   /* with side effects */
u8   p128_peek(const Picotron128 *p, u16 addr);
void p128_write(Picotron128 *p, u16 addr, u8 value);
void p128_clock(Picotron128 *p, u64 bus_cycles);  /* once per 1 MHz bus cycle */
bool p128_irq(const Picotron128 *p);       /* interrupt output asserted */

/* Host and tests. */
const char *p128_db9_device(const Picotron128 *p);  /* PTY alias/slave or "localhost:port" */
size_t p128_far_write(Picotron128 *p, const u8 *data, size_t n);  /* DB9 bytes toward the C128 */
size_t p128_far_read(Picotron128 *p, u8 *data, size_t n);         /* DB9 bytes from the C128 */
u32  p128_char_cycles(const Picotron128 *p);
u32  p128_baud(const Picotron128 *p);
