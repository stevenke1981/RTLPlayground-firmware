/*
 * Host test of the DHCP client (dhcp.c): giving a lease up. The switch goes
 * back to its static address when the server stops answering after a link
 * change, when the server sends a NAK, and when the lease runs out. uIP is
 * replaced at its edges: uip_send() captures what the client sends, and
 * replies are written into uip_appdata as the server's packets.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rtl837x_common.h"
#include "rtl837x_sfr.h"
#include "uip.h"
#include "dhcp.h"

extern struct dhcp_state dhcp_state;

/* ---------- platform mocks ---------- */

volatile uint32_t ticks;
char hostname[24] = "sw";
struct uip_eth_addr uip_ethaddr = { .addr = {0x02,0x11,0x22,0x33,0x44,0x55} };
uip_ipaddr_t uip_hostaddr, uip_draddr, uip_netmask;
u8_t uip_flags;
u16_t uip_len;
static uint8_t pkt[600];
void *uip_appdata = pkt;
volatile uint8_t SFR_DATA_24, SFR_DATA_16, SFR_DATA_8, SFR_DATA_0;

static int verbose = 0;
void print_string(const char *s) { if (verbose) fputs(s, stdout); }
void write_char(char c) { if (verbose) putchar(c); }
void print_byte(uint8_t v) { if (verbose) printf("%02x", v); }
void print_long(uint32_t v) { if (verbose) printf("%lu", (unsigned long)v); }
void itoa(uint8_t v) { if (verbose) printf("%d", v); }
void get_random_32(void) { SFR_DATA_24 = 0x12; SFR_DATA_16 = 0x34; SFR_DATA_8 = 0x56; SFR_DATA_0 = 0x78; }

static struct uip_udp_conn conn;
struct uip_udp_conn *uip_udp_new(uip_ipaddr_t *ripaddr, u16_t rport)
{
	memset(&conn, 0, sizeof(conn));
	conn.rport = rport;
	return &conn;
}

/* The first option byte of a client packet follows the 240-byte BOOTP header
 * with its magic cookie; the first option is always the message type. */
#define OPT 240
static int sent_n;
static uint8_t sent_type;
static uint32_t sent_tid;
void uip_send(const void *data, uint16_t len)
{
	const uint8_t *p = data;
	sent_n++;
	sent_type = p[OPT + 2];
	memcpy(&sent_tid, p + 4, 4);
}

/* ---------- helpers ---------- */

#define CLIENT_PORT HTONS(DHCPC_CLIENT_PORT)
enum { DISCOVER = 1, OFFER = 2, REQUEST = 3, ACK = 5, NAK = 6 };

static void poll(void)
{
	uip_flags = UIP_POLL;
	dhcp_callback(CLIENT_PORT);
}

/* Advance the clock second by second, polling once a second as uIP does */
static void run_secs(int n)
{
	while (n--) {
		ticks += SYS_TICK_HZ;
		poll();
	}
}

/* A server reply carrying the client's transaction id */
static void reply(uint8_t type, uint32_t lease)
{
	memset(pkt, 0, sizeof(pkt));
	pkt[0] = 2;
	memcpy(pkt + 4, &sent_tid, 4);
	pkt[16] = 192; pkt[17] = 168; pkt[18] = 80; pkt[19] = 189;	/* your_ip */
	pkt[236] = 0x63; pkt[237] = 0x82; pkt[238] = 0x53; pkt[239] = 0x63;
	uint8_t *o = pkt + OPT;
	*o++ = 53; *o++ = 1; *o++ = type;
	*o++ = 1; *o++ = 4; *o++ = 255; *o++ = 255; *o++ = 255; *o++ = 0;
	*o++ = 3; *o++ = 4; *o++ = 192; *o++ = 168; *o++ = 80; *o++ = 1;
	*o++ = 54; *o++ = 4; *o++ = 192; *o++ = 168; *o++ = 80; *o++ = 1;
	if (lease) {
		*o++ = 51; *o++ = 4;
		*o++ = lease >> 24; *o++ = lease >> 16; *o++ = lease >> 8; *o++ = lease;
	}
	*o = 255;
	uip_flags = UIP_NEWDATA;
	dhcp_callback(CLIENT_PORT);
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int ip_is(uip_ipaddr_t a, int b0, int b1, int b2, int b3)
{
	const uint8_t *p = (const uint8_t *)a;
	return p[0] == b0 && p[1] == b1 && p[2] == b2 && p[3] == b3;
}

/* Static 192.168.1.199/24 gw .1.1, then `ip dhcp` and a lease on 80.x */
static void boot_and_lease(uint32_t lease)
{
	memset(&dhcp_state, 0, sizeof(dhcp_state));
	dhcp_bound = 0;
	uip_ipaddr(&uip_hostaddr, 192, 168, 1, 199);
	uip_ipaddr(&uip_netmask, 255, 255, 255, 0);
	uip_ipaddr(&uip_draddr, 192, 168, 1, 1);
	dhcp_start();
	poll();
	CHECK(sent_type == DISCOVER);
	reply(OFFER, lease);
	CHECK(sent_type == REQUEST);
	reply(ACK, lease);
	CHECK(dhcp_bound);
	CHECK(ip_is(uip_hostaddr, 192, 168, 80, 189));
	CHECK(ip_is(uip_draddr, 192, 168, 80, 1));
}

static int is_static(void)
{
	return !dhcp_bound && ip_is(uip_hostaddr, 192, 168, 1, 199)
	       && ip_is(uip_netmask, 255, 255, 255, 0) && ip_is(uip_draddr, 192, 168, 1, 1);
}

/* ---------- tests ---------- */

static void test_link_change_silent_server(void)
{
	boot_and_lease(86400);
	sent_n = 0;
	dhcp_link_change();
	run_secs(1);
	CHECK(sent_n == 1 && sent_type == REQUEST);	/* asks at once */
	run_secs(58);
	CHECK(sent_n >= 11);				/* and again every few seconds */
	CHECK(dhcp_bound);				/* still inside the window */
	run_secs(1);
	CHECK(is_static());				/* gave up after 60 s */
	sent_n = 0;
	run_secs(3);
	CHECK(sent_n == 1 && sent_type == DISCOVER);	/* and looks for a server */
	reply(OFFER, 86400);
	reply(ACK, 86400);
	CHECK(dhcp_bound && ip_is(uip_hostaddr, 192, 168, 80, 189));
}

static void test_link_change_server_answers(void)
{
	boot_and_lease(86400);
	dhcp_link_change();
	run_secs(3);
	CHECK(sent_type == REQUEST);
	reply(ACK, 86400);
	run_secs(60);
	CHECK(dhcp_bound && ip_is(uip_hostaddr, 192, 168, 80, 189));
}

static void test_link_flaps_do_not_extend_window(void)
{
	boot_and_lease(86400);
	dhcp_link_change();
	run_secs(40);
	dhcp_link_change();
	run_secs(21);
	CHECK(is_static());
}

static void test_nak(void)
{
	boot_and_lease(86400);
	dhcp_link_change();
	run_secs(1);
	reply(NAK, 0);
	CHECK(is_static());
	sent_n = 0;
	run_secs(3);
	CHECK(sent_n == 1 && sent_type == DISCOVER);
}

/* A server that OFFERs and NAKs every REQUEST: one round per pause */
static void test_nak_loop_is_paced(void)
{
	boot_and_lease(86400);
	dhcp_link_change();
	run_secs(1);
	int discovers = 0;
	for (int s = 0; s < 30; s++) {
		reply(NAK, 0);			/* ignored unless a REQUEST is out */
		run_secs(1);
		if (sent_type == DISCOVER) {
			discovers++;
			reply(OFFER, 86400);	/* answered with a REQUEST */
		}
	}
	CHECK(discovers >= 5 && discovers <= 10);
	CHECK(is_static());
}

/* A NAK outside a REQUEST exchange is not acted on */
static void test_nak_while_leasing_ignored(void)
{
	boot_and_lease(86400);
	reply(NAK, 0);
	CHECK(dhcp_bound && ip_is(uip_hostaddr, 192, 168, 80, 189));
}

/* An ACK without T1 must not keep the T1 of the lease before it */
static void test_renewal_not_stale(void)
{
	boot_and_lease(86400);			/* T1 = 43200 */
	dhcp_link_change();
	run_secs(1);
	reply(ACK, 100);			/* now a 100 s lease, T1 = 50 */
	sent_n = 0;
	run_secs(51);
	CHECK(sent_n >= 1 && sent_type == REQUEST);
}

static void test_lease_expiry(void)
{
	boot_and_lease(100);
	run_secs(99);
	CHECK(dhcp_bound);		/* renewals at T1 went unanswered */
	CHECK(sent_type == REQUEST);
	run_secs(1);
	CHECK(is_static());
}

static void test_link_change_without_lease(void)
{
	memset(&dhcp_state, 0, sizeof(dhcp_state));
	dhcp_bound = 0;
	uip_ipaddr(&uip_hostaddr, 192, 168, 1, 199);
	dhcp_link_change();		/* DHCP off: nothing to confirm */
	CHECK(dhcp_state.state == DHCP_OFF);
	boot_and_lease(86400);
	dhcp_stop();			/* `ip <address>` stops the client */
	CHECK(is_static());		/* and finds the static address in place */
	sent_n = 0;
	dhcp_link_change();
	run_secs(40);
	CHECK(sent_n == 0);
}

static void test_restart_keeps_static_fallback(void)
{
	boot_and_lease(86400);
	dhcp_start();			/* e.g. the management VLAN changed */
	CHECK(dhcp_bound && ip_is(uip_hostaddr, 192, 168, 80, 189));
	dhcp_link_change();
	run_secs(61);
	CHECK(is_static());		/* not the leased address */
}

int main(int argc, char **argv)
{
	verbose = argc > 1;
	test_link_change_silent_server();
	test_link_change_server_answers();
	test_link_flaps_do_not_extend_window();
	test_nak();
	test_nak_loop_is_paced();
	test_nak_while_leasing_ignored();
	test_renewal_not_stale();
	test_lease_expiry();
	test_link_change_without_lease();
	test_restart_keeps_static_fallback();
	if (fails) {
		printf("test_dhcp: %d FAILED\n", fails);
		return 1;
	}
	printf("test_dhcp: all passed\n");
	return 0;
}
