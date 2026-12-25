/* PICOTRON/232/W C128 card: 6551 registers, pacing, interrupts, link
 * register, Hayes modem commands and (on POSIX hosts) a real TCP call. */
#define _DEFAULT_SOURCE
#include "picotron128.h"
#include <stdio.h>
#include <string.h>

#if PICOTRON128_HOST
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, m); ++failures; } } while (0)

static Picotron128 card;
static u64 now;

static void run(u64 cycles) {
    while (cycles--) p128_clock(&card, ++now);
}

static void setup(u8 page, u8 link) {
    p128_configure(&card, true, page, false, link, NULL, 0, NULL);
    now = 0;
    p128_reset(&card);
}

/* Through the registers, as a terminal program would. */
static void put_byte(u8 b) {
    for (int i = 0; i < 100000 && !(p128_read(&card, 0xDE01) & 0x10); ++i) run(1);
    p128_write(&card, 0xDE00, b);
}

static void put_text(const char *s) { while (*s) put_byte((u8)*s++); }

static size_t get_text(char *out, size_t max, u64 cycles) {
    size_t n = 0;
    while (cycles--) {
        run(1);
        if ((p128_peek(&card, 0xDE01) & 0x08) && n + 1 < max) out[n++] = (char)p128_read(&card, 0xDE00);
    }
    out[n] = 0;
    return n;
}

static void test_registers(void) {
    setup(0xDE, 0);
    CHECK(p128_decodes(&card, 0xDE00) && p128_decodes(&card, 0xDEFF), "I/O1 page decoded");
    CHECK(!p128_decodes(&card, 0xDF00) && !p128_decodes(&card, 0xDD00), "other pages left alone");
    CHECK(p128_peek(&card, 0xDE01) == 0x10, "after reset only TDRE");
    CHECK(p128_peek(&card, 0xDE05) == 'P' && p128_peek(&card, 0xDE06) == 'T', "signature");
    CHECK(p128_peek(&card, 0xDE0D) == 'P' && p128_peek(&card, 0xDEFE) == 'T', "mirrored every 8 bytes");
    CHECK(p128_peek(&card, 0xDE07) == 0x04, "control 0000: enhanced speed active");
    CHECK((p128_peek(&card, 0xDE04) & 0x0F) == 0x0C, "link register: DB9, Wi-Fi board, Wi-Fi up");
    p128_write(&card, 0xDE03, 0x1F);
    CHECK(p128_baud(&card) == 38400, "SwiftLink 1111 = 38400");
    CHECK(p128_char_cycles(&card) == 257, "10 bits at 38400 on the PAL bus clock");
    p128_write(&card, 0xDE07, 1);
    CHECK(p128_peek(&card, 0xDE07) == 0x00, "speed register locked unless control is 0000");
    p128_write(&card, 0xDE03, 0x10);
    p128_write(&card, 0xDE07, 1);
    CHECK(p128_baud(&card) == 115200 && p128_peek(&card, 0xDE07) == 0x05, "Turbo232 115200");
    p128_write(&card, 0xDE02, 0xEB);
    p128_write(&card, 0xDE01, 0);
    CHECK(p128_peek(&card, 0xDE02) == 0xE0, "programmed reset keeps parity bits only");
    setup(0xDF, 0);
    CHECK(p128_decodes(&card, 0xDF08) && !p128_decodes(&card, 0xDE00), "I/O2 page by jumper");
}

static void test_receive(void) {
    setup(0xDE, 0);
    p128_write(&card, 0xDE03, 0x1F);
    p128_write(&card, 0xDE02, 0x09);            /* DTR, receive interrupt on */
    p128_far_write(&card, (const u8 *)"AB", 2);
    run(1);
    CHECK(p128_irq(&card), "interrupt on receive");
    u8 st = p128_read(&card, 0xDE01);
    CHECK((st & 0x88) == 0x88, "RDRF and IRQ in status");
    CHECK(!p128_irq(&card), "status read clears the interrupt");
    CHECK(p128_read(&card, 0xDE00) == 'A', "first byte");
    run(100);
    CHECK(!(p128_peek(&card, 0xDE01) & 0x08), "next byte waits one character time");
    run(200);
    CHECK((p128_peek(&card, 0xDE01) & 0x08) && p128_read(&card, 0xDE00) == 'B', "second byte after 257 cycles");
    p128_write(&card, 0xDE02, 0x00);            /* DTR off: receiver disabled */
    p128_far_write(&card, (const u8 *)"C", 1);
    run(1000);
    CHECK(!(p128_peek(&card, 0xDE01) & 0x08), "nothing without DTR");
}

static void test_transmit(void) {
    setup(0xDE, 0);
    p128_write(&card, 0xDE03, 0x1F);
    p128_write(&card, 0xDE02, 0x0B);
    put_text("hello");
    run(2000);
    u8 buf[16];
    size_t n = p128_far_read(&card, buf, sizeof(buf));
    CHECK(n == 5 && !memcmp(buf, "hello", 5), "bytes reach the DB9");
    p128_write(&card, 0xDE02, 0x07);            /* transmit interrupt */
    CHECK(p128_irq(&card), "TX interrupt with TDRE set");
    p128_read(&card, 0xDE01);
    p128_write(&card, 0xDE00, 'x');
    CHECK(!(p128_peek(&card, 0xDE01) & 0x10), "TDRE clears on write");
    run(300);
    CHECK((p128_peek(&card, 0xDE01) & 0x90) == 0x90, "TDRE back with an interrupt");
}

static void test_link_and_modem_commands(void) {
    setup(0xDE, 0);
    p128_write(&card, 0xDE03, 0x1F);
    p128_write(&card, 0xDE02, 0x0B);
    p128_write(&card, 0xDE04, 0x01);
    CHECK(p128_peek(&card, 0xDE04) & 1, "modem selected");
    CHECK(p128_peek(&card, 0xDE01) & 0x20, "no carrier: DCD bit set");
    char got[256];
    put_text("AT\r");
    get_text(got, sizeof(got), 20000);
    CHECK(!strcmp(got, "AT\r\r\nOK\r\n"), "AT answers OK with echo");
    put_text("ATE0V0\r");
    get_text(got, sizeof(got), 20000);
    put_text("ATX4\r");
    get_text(got, sizeof(got), 20000);
    CHECK(!strcmp(got, "0\r"), "numeric results");
    put_text("ATDT\r");
    get_text(got, sizeof(got), 20000);
    CHECK(!strcmp(got, "4\r"), "dial without a host is an error");
    put_text("ATO\r");
    get_text(got, sizeof(got), 20000);
    CHECK(!strcmp(got, "3\r"), "ATO without a call: NO CARRIER");
    CHECK(!card.save_requested, "no save yet");
    p128_write(&card, 0xDE04, 0x81);
    CHECK(card.save_requested && card.link_default == 1, "bit 7 keeps the modem for power-on");
    p128_reset(&card);
    now = 0;
    CHECK(p128_peek(&card, 0xDE04) & 1, "after RESET the saved link");
    CHECK(p128_peek(&card, 0xDE01) == 0x30, "6551 reset; modem link without carrier");
    p128_write(&card, 0xDE04, 0x00);
    CHECK(!(p128_peek(&card, 0xDE01) & 0x20), "DB9: DCD asserted");
}

#if PICOTRON128_HOST
static void test_tcp_call(void) {
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(sa);
    CHECK(lfd >= 0 && bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(lfd, 1) == 0, "listener");
    getsockname(lfd, (struct sockaddr *)&sa, &len);
    fcntl(lfd, F_SETFL, fcntl(lfd, F_GETFL, 0) | O_NONBLOCK);

    setup(0xDE, 1);
    p128_write(&card, 0xDE03, 0x10);            /* 230400 */
    p128_write(&card, 0xDE02, 0x0B);
    char cmd[64], got[512];
    snprintf(cmd, sizeof(cmd), "ATE0DT127.0.0.1:%u\r", ntohs(sa.sin_port));
    put_text(cmd);
    int peer = -1;
    for (int i = 0; i < 2000 && peer < 0; ++i) { run(1000); peer = accept(lfd, NULL, NULL); }
    CHECK(peer >= 0, "the modem connected");
    get_text(got, sizeof(got), 20000);
    CHECK(strstr(got, "CONNECT 230400") != NULL, "CONNECT with the 6551 rate");
    CHECK(!(p128_peek(&card, 0xDE01) & 0x20) && (p128_peek(&card, 0xDE04) & 0x10), "carrier and online bit");

    /* Server -> C128 with Telnet negotiation stripped and answered. */
    static const u8 neg[] = { 255, 253, 24, 255, 251, 1, 'h', 'i', 255, 255 };
    (void)!write(peer, neg, sizeof(neg));
    get_text(got, sizeof(got), 20000);
    CHECK(!strcmp(got, "hi\xff"), "Telnet bytes stripped, IAC IAC kept once");
    u8 reply[16];
    fcntl(peer, F_SETFL, fcntl(peer, F_GETFL, 0) | O_NONBLOCK);
    ssize_t r = read(peer, reply, sizeof(reply));
    static const u8 want[] = { 255, 252, 24, 255, 253, 1 };
    CHECK(r == (ssize_t)sizeof(want) && !memcmp(reply, want, sizeof(want)), "WONT TTYPE, DO ECHO");

    /* C128 -> server, 0xFF doubled. */
    put_text("ok");
    put_byte(0xFF);
    run(5000);
    r = read(peer, reply, sizeof(reply));
    CHECK(r == 4 && !memcmp(reply, "ok\xff\xff", 4), "data out, IAC doubled");

    /* +++ with guard times, then ATH. */
    run(P128_CLOCK_HZ + 1000);
    put_text("+++");
    run(P128_CLOCK_HZ + 5000);
    get_text(got, sizeof(got), 20000);
    CHECK(strstr(got, "OK") != NULL, "escape to command mode");
    put_text("ATH\r");
    get_text(got, sizeof(got), 20000);
    CHECK(strstr(got, "OK") != NULL && !(p128_peek(&card, 0xDE04) & 0x10), "hung up");
    close(peer);

    /* A refused call: nothing listens on the old port now. */
    close(lfd);
    snprintf(cmd, sizeof(cmd), "ATDT127.0.0.1:%u\r", ntohs(sa.sin_port));
    put_text(cmd);
    get_text(got, sizeof(got), 200000);
    CHECK(strstr(got, "BUSY") != NULL, "refused connection: BUSY");
}
#endif

#if PICOTRON128_HOST
static void test_pty_alias(void) {
    char dir[] = "/tmp/test-picotron128-XXXXXX", file[64], link[64];
    CHECK(mkdtemp(dir) != NULL, "temp dir");
    snprintf(file, sizeof(file), "%s/keep", dir);
    snprintf(link, sizeof(link), "%s/db9", dir);
    FILE *f = fopen(file, "w");
    fputs("precious", f);
    fclose(f);

    p128_configure(&card, true, 0xDE, false, 0, "pty", 0, file);
    struct stat st;
    CHECK(lstat(file, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 8, "a regular file is never replaced");
    CHECK(card.pty_link[0] == 0 && p128_db9_device(&card)[0], "PTY still opened, without the alias");
    p128_shutdown(&card);
    CHECK(lstat(file, &st) == 0 && S_ISREG(st.st_mode), "nor removed at exit");

    CHECK(symlink("/nonexistent", link) == 0, "stale alias");
    p128_configure(&card, true, 0xDE, false, 0, "pty", 0, link);
    char target[64] = "";
    ssize_t n = readlink(link, target, sizeof(target) - 1);
    if (n > 0) target[n] = 0;
    CHECK(!strcmp(target, card.pty_slave), "a stale symlink is replaced");
    p128_shutdown(&card);
    CHECK(lstat(link, &st) != 0, "our alias removed at exit");
    unlink(file);
    rmdir(dir);
}
#endif

int main(void) {
    p128_init(&card);
    test_registers();
    test_receive();
    test_transmit();
    test_link_and_modem_commands();
#if PICOTRON128_HOST
    test_tcp_call();
    test_pty_alias();
#endif
    p128_shutdown(&card);
    if (failures) { fprintf(stderr, "test-picotron128: %d failures\n", failures); return 1; }
    puts("test-picotron128: OK");
    return 0;
}
