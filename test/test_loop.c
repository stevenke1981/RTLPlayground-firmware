/*
 * Host test of loop detection (rtl837x_loop.c). The MSTP state register is
 * the simulated register file of hw_mock.c; probes are captured at the
 * tcpip_output() edge and fed back in the switch's receive layout.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rtl837x_common.h"
#include "machine.h"
#include "uip.h"
#include "rtl837x_regs.h"
#include "rtl837x_stp.h"
#include "rtl837x_loop.h"
#include "hw_mock.h"

/* ---------- platform mocks ---------- */

uint8_t uip_buf[UIP_CONF_BUFFER_ALLOC_SIZE];
u16_t uip_len;
struct uip_eth_addr uip_ethaddr = { .addr = {0x02,0x11,0x22,0x33,0x44,0x55} };
const struct machine machine = {
			   .log_to_phys_port = {5, 1, 2, 3, 4, 6, 7, 8, 9} };
bool stp_enabled;
volatile uint32_t ticks;
uint8_t outbuf[TCP_OUTBUF_SIZE];	/* the JSON helpers in httpd/html_out.c write here */
uint16_t slen;

static int verbose = 0;
void print_string(const char *s) { if (verbose) fputs(s, stdout); }
void write_char(char c) { if (verbose) putchar(c); }
void print_phys_port(uint8_t p) { if (verbose) printf("%d", machine.log_to_phys_port[p]); }
void itoa(uint8_t v) { if (verbose) printf("%d", v); }
void itoa_short(uint16_t v) { if (verbose) printf("%d", v); }

uint16_t strtox(uint8_t *dst, const char *s)
{
	size_t n = strlen(s);
	memcpy(dst, s, n);
	return (uint16_t)n;
}

static uint16_t hw_links;
uint16_t port_link_mask(void)
{
	return hw_links;
}

/* Probes that tcpip_output() was asked to send, as the frame at uip_buf+12 */
#define CAP_MAX 16
#define PROBE_LEN 68
static uint8_t cap[CAP_MAX][PROBE_LEN];
static uint16_t cap_len[CAP_MAX];
static int cap_n;

void tcpip_output(void)
{
	if (cap_n < CAP_MAX) {
		cap_len[cap_n] = uip_len;
		memcpy(cap[cap_n], uip_buf + 12, uip_len);
	}
	cap_n++;
}

/* ---------- test helpers ---------- */

static int tests_run, tests_failed;
#define CHECK(cond, msg) do {                                         \
	tests_run++;                                                  \
	if (!(cond)) { tests_failed++;                                \
		printf("  FAIL: %s  (%s:%d)\n", (msg), __FILE__, __LINE__); \
	} else { printf("  ok:   %s\n", (msg)); }                      \
} while (0)

#define ALL_FORWARDING 0xffffffffu

/* Port state in the MSTP register: ports 0-3 in the least significant byte
 * (reg_read_m() puts SFR_DATA_0 into sfr_data[3], rtl837x_stp.c:452), two bits
 * per port, so port p is at bit (p >> 2) * 8 + (p & 3) * 2. */
static unsigned port_bit(unsigned p)
{
	return (p >> 2) * 8 + (p & 3) * 2;
}

static unsigned port_state(uint32_t reg, unsigned p)
{
	return (reg >> port_bit(p)) & 3;
}

static uint32_t mstp(void)
{
	return hw_reg_get(RTL837X_MSTP_STATES);
}

static void mstp_reset(void)
{
	hw_reg_set(RTL837X_MSTP_STATES, ALL_FORWARDING);
}

/* Seconds of the loop timer: the firmware counts SYS_TICK_HZ per second */
static void advance(int secs)
{
	for (int i = 0; i < secs; i++) {
		ticks += SYS_TICK_HZ;
		loop_tick();
	}
}

static void cap_reset(void)
{
	cap_n = 0;
}

/* Turn a captured probe into the frame the switch hands to the CPU when it
 * comes back in on port rx: dst/src, the RTL tag with the ingress port in the
 * low byte of pmask, a 4-byte VLAN tag, then the EtherType and payload. */
static void rx_from_probe(int idx, uint8_t rx)
{
	const uint8_t *f = cap[idx];
	uint16_t flen = cap_len[idx];

	memset(uip_buf, 0, sizeof(uip_buf));
	memcpy(uip_buf, f, 12);
	memcpy(uip_buf + 12, f + 12, 8);
	uip_buf[18] = 0;
	uip_buf[19] = rx;
	uip_buf[20] = 0x81; uip_buf[21] = 0x00; uip_buf[22] = 0x00; uip_buf[23] = 0x01;
	memcpy(uip_buf + 24, f + 20, flen - 20);
	uip_len = flen + 4;
}

/* Index of the captured probe that left port p, or -1 */
static int cap_for_port(int p)
{
	for (int i = 0; i < cap_n && i < CAP_MAX; i++)
		if (cap[i][25] == p)
			return i;
	return -1;
}

/* Blocked mask as /loop.json reports it: the module's own state stays private */
static uint16_t blocked_mask(void)
{
	uint16_t mask = 0;

	slen = 0;
	send_loop();
	outbuf[slen] = 0;
	for (unsigned p = 0; p < 9; p++) {
		char pat[40];
		snprintf(pat, sizeof(pat), "\"port\":%u,\"blocked\":true", (unsigned)machine.log_to_phys_port[p]);
		if (strstr((const char *)outbuf, pat))
			mask |= PORT_BIT(p);
	}
	return mask;
}

static void reset_all(void)
{
	loop_release_all();
	mstp_reset();
	cap_reset();
	hw_links = 0;
	loop_recover = LOOP_RECOVER_DEFAULT_S;
	loop_interval = LOOP_INTERVAL_DEFAULT_S;
}

/* ---------- tests ---------- */

static void test_disabled_sends_nothing(void)
{
	printf("(a) disabled: no probe\n");
	reset_all();
	hw_links = PORT_BIT(3) | PORT_BIT(4) | PORT_BIT(5);
	loop_enabled = 0;
	advance(20);
	CHECK(cap_n == 0, "no probe with loop_enabled = 0");
}


static void test_probe_layout(void)
{
	uint16_t nonce;
	int n;

	printf("(b) enabled: one probe per linked port, byte layout\n");
	reset_all();
	hw_links = PORT_BIT(3) | PORT_BIT(4) | PORT_BIT(5);
	nonce = (uint16_t)ticks;
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S - 1);
	CHECK(cap_n == 0, "nothing before the interval has elapsed");
	advance(1);
	CHECK(cap_n == 3, "one probe per linked port after the interval");

	n = cap_for_port(3);
	CHECK(n >= 0 && n < CAP_MAX, "probe sent out of port 3");
	if (n < 0 || n >= CAP_MAX)
		return;
	for (int i = 0; i < cap_n; i++) {
		const uint8_t *f = cap[i];
		int p = f[25];
		int ok = cap_len[i] == PROBE_LEN;
		for (int k = 0; k < 6; k++)
			ok = ok && f[k] == 0xff;
		ok = ok && f[6] == 0x0a && f[7] == 0x11 && f[8] == 0x22 && f[9] == 0x33
		     && f[10] == 0x44 && f[11] == 0x55;
		ok = ok && f[12] == 0x88 && f[13] == 0x99 && f[14] == 4 && f[15] == 0
		     && f[16] == 0x00 && f[17] == 0x20;
		ok = ok && f[18] == 0x00 && f[19] == (uint8_t)(1u << p);
		ok = ok && f[20] == 0x90 && f[21] == 0x00;
		ok = ok && f[22] == 'R' && f[23] == 'L' && f[24] == 'D';
		ok = ok && f[26] == (uint8_t)(nonce >> 8) && f[27] == (uint8_t)nonce;
		for (int k = 28; k < PROBE_LEN; k++)
			ok = ok && f[k] == 0;
		CHECK(ok, "probe frame bytes match the layout");
		if (!ok)
			printf("    port %d frame %02x %02x\n", p, f[0], f[19]);
	}
}


static void test_loopback_blocks_rx(void)
{
	uint32_t before;
	int n;

	printf("(c) probe returning on port 6 blocks port 6 only\n");
	reset_all();
	hw_links = PORT_BIT(3);
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	n = cap_for_port(3);
	CHECK(n >= 0, "have a probe from port 3");
	if (n < 0)
		return;

	rx_from_probe(n, 6);
	before = mstp();
	loop_in();
	CHECK(uip_len == 0, "frame consumed");
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "port 6 discarding");
	uint32_t expect = (ALL_FORWARDING & ~(3u << port_bit(6))) | ((uint32_t)STP_DISCARDING << port_bit(6));
	CHECK(mstp() == expect, "all other port bits unchanged");
	CHECK(mstp() != before, "register changed");
	CHECK(blocked_mask() == PORT_BIT(6), "only port 6 in the blocked mask");
	CHECK(port_state(mstp(), 3) == STP_FORWARDING, "transmitting port 3 untouched");
	loop_release_all();
}


static void test_rejects(void)
{
	int n;

	printf("(d) bad probes change nothing\n");
	reset_all();
	hw_links = PORT_BIT(3);
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}

	rx_from_probe(n, 6);
	uip_buf[30] ^= 0x01;
	loop_in();
	CHECK(mstp() == ALL_FORWARDING && blocked_mask() == 0, "wrong nonce ignored");

	rx_from_probe(n, 6);
	uip_buf[7] ^= 0x01;
	loop_in();
	CHECK(mstp() == ALL_FORWARDING && blocked_mask() == 0, "wrong source ignored");

	rx_from_probe(n, 6);
	uip_buf[27] = 'X';
	loop_in();
	CHECK(mstp() == ALL_FORWARDING && blocked_mask() == 0, "wrong magic ignored");

	rx_from_probe(n, 6);
	uip_len = 31;
	loop_in();
	CHECK(mstp() == ALL_FORWARDING && blocked_mask() == 0, "short frame ignored");

	rx_from_probe(n, 9);
	loop_in();
	CHECK(mstp() == ALL_FORWARDING && blocked_mask() == 0, "ingress on the CPU port ignored");

	/* Port 3 is blocked; its own probe returning on 6 is the mirror of a cut loop */
	rx_from_probe(n, 3);
	loop_in();
	CHECK(port_state(mstp(), 3) == STP_DISCARDING && blocked_mask() == PORT_BIT(3),
	      "port 3 blocked by its probe returning on 3");
	rx_from_probe(n, 6);
	loop_in();
	CHECK(port_state(mstp(), 6) == STP_FORWARDING && !(blocked_mask() & PORT_BIT(6)),
	      "probe from a blocked transmit port does not block the receive port");
	loop_release_all();
}


static void test_recovery(void)
{
	int n;

	printf("(e) release after recover seconds, on link down, never with 0\n");
	reset_all();
	hw_links = PORT_BIT(3) | PORT_BIT(6);
	loop_recover = 10;
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}
	rx_from_probe(n, 6);
	loop_in();
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "port 6 blocked");

	advance(9);
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "still blocked after 9 s");
	advance(1);
	CHECK(port_state(mstp(), 6) == STP_FORWARDING && !(blocked_mask() & PORT_BIT(6)),
	      "released after 10 s");

	rx_from_probe(n, 6);
	loop_in();
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "a probe after release blocks it again");

	hw_links &= ~PORT_BIT(6);
	advance(1);
	CHECK(port_state(mstp(), 6) == STP_FORWARDING && blocked_mask() == 0, "released at once on link down");

	loop_recover = 0;
	hw_links = PORT_BIT(3) | PORT_BIT(6);
	rx_from_probe(n, 6);
	loop_in();
	advance(200);
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "recover 0: still blocked after 200 s");
	loop_release_all();
	CHECK(port_state(mstp(), 6) == STP_FORWARDING, "loopdet clear releases it");

	loop_recover = 10;
	rx_from_probe(n, 6);
	loop_in();
	loop_disable();
	CHECK(port_state(mstp(), 6) == STP_FORWARDING && blocked_mask() == 0, "loopdet off releases blocked ports");
	cap_reset();
	loop_enable();
	loop_disable();
	advance(20);
	CHECK(cap_n == 0, "no probes after loopdet off");
}


static void test_stp_owns_states(void)
{
	printf("(f) STP on: no block, no probe\n");
	reset_all();
	hw_links = PORT_BIT(3);
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	int n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}
	stp_enabled = true;
	cap_reset();
	rx_from_probe(n, 6);
	loop_in();
	CHECK(mstp() == ALL_FORWARDING && blocked_mask() == 0, "probe ignored while STP runs");
	advance(10);
	CHECK(cap_n == 0, "no probe while STP runs");
	CHECK(blocked_mask() == 0, "blocked mask stays clear");
	stp_enabled = false;
	loop_disable();
}


static void test_json(void)
{
	printf("(g) /loop.json lists the blocked port\n");
	reset_all();
	hw_links = PORT_BIT(3);
	loop_recover = 10;
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	int n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}
	rx_from_probe(n, 6);
	loop_in();
	slen = 0;
	send_loop();
	outbuf[slen] = 0;
	CHECK(strncmp((const char *)outbuf, "HTTP/1.1 200 OK", 15) == 0, "response starts with the JSON header");
	CHECK(strstr((const char *)outbuf, "{\"on\":true,\"interval\":5,\"recover\":10,") != NULL,
	      "object head: on, interval, recover");
	CHECK(strstr((const char *)outbuf, "\"port\":7,\"blocked\":true,\"count\":") != NULL,
	      "logical port 6 (physical 7) reported blocked");
	CHECK(strstr((const char *)outbuf, "\"left\":10},") != NULL, "blocked port shows 10 s left");
	CHECK(strstr((const char *)outbuf, "\"stp\":false") != NULL, "stp false");
	loop_disable();
}


static void test_recover_raised_while_blocked(void)
{
	int n;

	printf("(h) recover set from 0 while a port is blocked: counts from the new value\n");
	reset_all();
	hw_links = PORT_BIT(3) | PORT_BIT(6);
	loop_recover = 0;
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}
	rx_from_probe(n, 6);
	loop_in();
	advance(100);
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "recover 0: still blocked after 100 s");

	loop_recover_set(10);
	advance(9);
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "recover set to 10 while blocked: still blocked after 9 s");
	advance(1);
	CHECK(port_state(mstp(), 6) == STP_FORWARDING && blocked_mask() == 0,
	      "recover set to 10 while blocked: released after 10 s, not after 65535 s");
	loop_disable();
}


static void test_zero_counter_with_recover_on(void)
{
	int n;

	printf("(i) counter 0 with recover on (set without the setter): released on the next tick\n");
	reset_all();
	hw_links = PORT_BIT(3) | PORT_BIT(6);
	loop_recover = 0;
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}
	rx_from_probe(n, 6);
	loop_in();
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "port 6 blocked with recover 0");

	loop_recover = 10;
	advance(1);
	CHECK(port_state(mstp(), 6) == STP_FORWARDING && blocked_mask() == 0,
	      "released at once, not after 65535 s");
	loop_disable();
}


static void test_blocked_port_not_probed(void)
{
	int n;

	printf("(j) a blocked port sends no probe, the other linked ports still do\n");
	reset_all();
	hw_links = PORT_BIT(3) | PORT_BIT(6);
	loop_enable();
	advance(LOOP_INTERVAL_DEFAULT_S);
	n = cap_for_port(3);
	if (n < 0) {
		CHECK(0, "have a probe from port 3");
		return;
	}
	rx_from_probe(n, 6);
	loop_in();
	CHECK(port_state(mstp(), 6) == STP_DISCARDING, "port 6 blocked");

	cap_reset();
	advance(LOOP_INTERVAL_DEFAULT_S);
	CHECK(cap_n == 1, "one probe per unblocked linked port");
	CHECK(cap_for_port(6) < 0, "no probe out of blocked port 6");
	CHECK(cap_for_port(3) == 0, "probe out of port 3 still sent");
	loop_disable();
}


int main(int argc, char **argv)
{
	verbose = argc > 1;
	hw_reset();
	test_disabled_sends_nothing();
	test_probe_layout();
	test_loopback_blocks_rx();
	test_rejects();
	test_recovery();
	test_stp_owns_states();
	test_json();
	test_recover_raised_while_blocked();
	test_zero_counter_with_recover_on();
	test_blocked_port_not_probed();
	printf("%d checks, %d failed\n", tests_run, tests_failed);
	return tests_failed ? 1 : 0;
}
