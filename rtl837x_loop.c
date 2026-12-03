/*
 * Loop detection for the RTL837x platform: software probes on every linked port
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "rtl837x_regs.h"
#include "rtl837x_stp.h"
#include "rtl837x_port.h"
#include "rtl837x_loop.h"
#include "machine.h"
#include "timer.h"
#include "uip.h"
#include "page_impl.h"

#pragma codeseg BANK4
#pragma constseg BANK4

extern __xdata uint8_t sfr_data[4];
extern __code const struct machine machine;
extern __xdata uint8_t outbuf[TCP_OUTBUF_SIZE];
extern __xdata uint16_t slen;
extern volatile __xdata uint32_t ticks;

#define LOOP_ETHERTYPE		0x9000	/* Ethernet loopback test type, not used by any other frame here */
#define LOOP_PAYLOAD_LEN	46	/* minimum Ethernet payload, as LLDP pads (rtl837x_lldp.c:178) */
#define LOOP_SRC_PREFIX		0x0a	/* locally administered, unicast; cannot be a flash MAC (bit 1 clear) */
#define LOOP_NONCE_OFS		4	/* payload offsets: 'R' 'L' 'D' port nonce(2) */
#define LOOP_PORT_OFS		3

/* Receive side: the switch inserts a 4-byte VLAN tag after the 8-byte RTL tag,
 * so everything from the EtherType on sits 4 bytes later than in the probe. */
#define LOOP_RX_PMASK_LO	19	/* RTL tag pmask low byte, rtl837x_stp.c:980 */
#define LOOP_RX_PAYLOAD		26
#define LOOP_RX_MIN_LEN		(LOOP_RX_PAYLOAD + 6)

/* Frame layout relative to &uip_buf[RTL_FRAME_DESC_SIZE], as rtl837x_lldp.c:83-92 */
struct loop_pkt {
	struct uip_eth_addr dst;
	struct uip_eth_addr src;
	struct rtl_tag rtl_tag;
	uint16_t ether_type;
	uint8_t payload[LOOP_PAYLOAD_LEN];
};

#define LOOP_O ((__xdata struct loop_pkt *)&uip_buf[RTL_FRAME_DESC_SIZE])

__xdata uint8_t loop_enabled = 0;
__xdata uint8_t loop_interval = LOOP_INTERVAL_DEFAULT_S;
__xdata uint16_t loop_recover = LOOP_RECOVER_DEFAULT_S;

static __xdata uint16_t loop_blocked;
static __xdata uint16_t loop_nonce;
static __xdata uint8_t loop_secs;
static __xdata uint16_t loop_left[CPU_LOGICAL_PORT];
static __xdata uint8_t loop_count[CPU_LOGICAL_PORT];
static __xdata struct timer loop_timer;


/* Same arithmetic as stp_state_set (rtl837x_stp.c:447-458): two bits per
 * logical port, byte 3 - (port >> 2), shift (port << 1) & 7. */
static void loop_state_set(__xdata uint8_t port, __xdata uint8_t state)
{
	static __xdata uint8_t b, sh;

	b = 3 - (port >> 2);
	sh = (port << 1) & 7;
	reg_read_m(RTL837X_MSTP_STATES);
	sfr_data[b] = (sfr_data[b] & ~(uint8_t)(3 << sh)) | (uint8_t)(state << sh);
	reg_write_m(RTL837X_MSTP_STATES);
}


static void loop_release(__xdata uint8_t port)
{
	loop_state_set(port, STP_FORWARDING);
	loop_blocked &= ~PORT_BIT(port);
	print_string("LOOP: port ");
	print_phys_port(port);
	print_string(" released\n");
}


static void loop_block(__xdata uint8_t rx, __xdata uint8_t tx)
{
	loop_state_set(rx, STP_DISCARDING);
	loop_blocked |= PORT_BIT(rx);
	loop_left[rx] = loop_recover;
	if (loop_count[rx] < 255)
		loop_count[rx]++;
	print_string("LOOP: port ");
	print_phys_port(rx);
	print_string(" blocked, probe from port ");
	print_phys_port(tx);
	print_string("\n");
}


void loop_enable(void) __banked
{
	/* The low 16 bits of the tick counter: a torn read only changes the nonce */
	loop_nonce = (uint16_t)ticks;
	loop_secs = 0;
	timer_set(&loop_timer, SYS_TICK_HZ);
	loop_enabled = 1;
}


void loop_release_all(void) __banked
{
	static __xdata uint8_t p;

	/* STP owns the states while it runs and has already rewritten them */
	if (stp_enabled) {
		loop_blocked = 0;
		return;
	}
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++)
		if (loop_blocked & PORT_BIT(p))
			loop_release(p);
}


/* loopdet recover: the blocked ports count the new time from now. A port blocked
 * while recovery was off holds 0 and would otherwise wrap in loop_tick(). */
void loop_recover_set(__xdata uint16_t secs) __banked
{
	uint8_t p;

	loop_recover = secs;
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++)
		if (loop_blocked & PORT_BIT(p))
			loop_left[p] = secs;
}


void loop_disable(void) __banked
{
	loop_enabled = 0;
	loop_release_all();
}


static void loop_send(__xdata uint8_t port)
{
	memset(LOOP_O->dst.addr, 0xff, MAC_ADDR_LEN);
	memcpy(LOOP_O->src.addr, uip_ethaddr.addr, MAC_ADDR_LEN);
	LOOP_O->src.addr[0] = LOOP_SRC_PREFIX;

	LOOP_O->rtl_tag.tag = HTONS(RTL_FRAME_TAG_ID);
	LOOP_O->rtl_tag.version = RTL_FRAME_TAG_VERSION;
	LOOP_O->rtl_tag.reason = 0x00;
	LOOP_O->rtl_tag.flags = HTONS(RTL_TAG_LEARN_DIS);
	LOOP_O->rtl_tag.pmask = HTONS(PORT_BIT(port));
	LOOP_O->ether_type = HTONS(LOOP_ETHERTYPE);

	memset(LOOP_O->payload, 0, LOOP_PAYLOAD_LEN);
	LOOP_O->payload[0] = 'R';
	LOOP_O->payload[1] = 'L';
	LOOP_O->payload[2] = 'D';
	LOOP_O->payload[LOOP_PORT_OFS] = port;
	LOOP_O->payload[LOOP_NONCE_OFS] = loop_nonce >> 8;
	LOOP_O->payload[LOOP_NONCE_OFS + 1] = loop_nonce;

	uip_len = MAC_ADDR_LEN + MAC_ADDR_LEN + sizeof(struct rtl_tag) + 2 + LOOP_PAYLOAD_LEN;
	tcpip_output();
}


static bool loop_src_is_ours(void)
{
	uint8_t i;

	if (uip_buf[6] != LOOP_SRC_PREFIX)
		return false;
	for (i = 0; i < 5; i++)
		if (uip_buf[7 + i] != uip_ethaddr.addr[1 + i])
			return false;
	return true;
}


/* Called from handle_rx() for an EtherType 0x9000 frame, see rtlplayground.c. */
void loop_in(void) __banked
{
	uint8_t rx, tx;
	uint16_t nonce;

	if (uip_len < LOOP_RX_MIN_LEN || !loop_src_is_ours())
		goto drop;
	if (uip_buf[LOOP_RX_PAYLOAD] != 'R' || uip_buf[LOOP_RX_PAYLOAD + 1] != 'L'
	    || uip_buf[LOOP_RX_PAYLOAD + 2] != 'D')
		goto drop;
	tx = uip_buf[LOOP_RX_PAYLOAD + LOOP_PORT_OFS];
	nonce = ((uint16_t)uip_buf[LOOP_RX_PAYLOAD + LOOP_NONCE_OFS] << 8)
	        | uip_buf[LOOP_RX_PAYLOAD + LOOP_NONCE_OFS + 1];
	if (nonce != loop_nonce)
		goto drop;
	rx = uip_buf[LOOP_RX_PMASK_LO] & 0x0f;
	if (!MACHINE_PORT_VALID(rx) || !MACHINE_PORT_VALID(tx))
		goto drop;
	/* STP is in charge, or the probe is the mirror of one already cut */
	if (stp_enabled || (loop_blocked & (PORT_BIT(rx) | PORT_BIT(tx))))
		goto drop;
	loop_block(rx, tx);
drop:
	uip_len = 0;
}


/* Once per second from handle_tick(); the hook checks loop_enabled first. */
void loop_tick(void) __banked
{
	static __xdata uint16_t links;
	static __xdata uint8_t p;

	if (!loop_enabled || !timer_expired(&loop_timer))
		return;
	timer_reset(&loop_timer);

	if (stp_enabled) {
		loop_blocked = 0;
		return;
	}

	links = port_link_mask();
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		if (!(loop_blocked & PORT_BIT(p)))
			continue;
		/* loop_left == 0 with recovery on: armed while recovery was off, release now */
		if (!(links & PORT_BIT(p)) || (loop_recover && (loop_left[p] == 0 || --loop_left[p] == 0)))
			loop_release(p);
	}

	if (++loop_secs < loop_interval)
		return;
	loop_secs = 0;
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++)
		if ((links & PORT_BIT(p)) && !(loop_blocked & PORT_BIT(p)))
			loop_send(p);
}


void loop_show(void) __banked
{
	static __xdata uint8_t p;

	print_string("Loop detection: ");
	print_string(loop_enabled ? "on" : "off");
	print_string(", probe every ");
	itoa(loop_interval);
	print_string(" s, release after ");
	if (loop_recover) {
		itoa_short(loop_recover);
		print_string(" s\n");
	} else {
		print_string("never (until cleared or link down)\n");
	}
	if (stp_enabled)
		print_string("Spanning tree is on: loop detection is inactive\n");
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		print_string("port ");
		print_phys_port(p);
		if (loop_blocked & PORT_BIT(p)) {
			print_string(" blocked, release in ");
			itoa_short(loop_recover ? loop_left[p] : 0);
			print_string(" s");
		} else {
			print_string(" forwarding");
		}
		print_string(", detections ");
		itoa(loop_count[p]);
		print_string("\n");
	}
}


void send_loop(void) __banked
{
	static __xdata uint8_t p;
	/* A plain uint8_t, not a "!= 0" expression: SDCC would keep that in a
	 * bit spill slot, which costs a byte of the stack's internal RAM. */
	static __xdata uint8_t blocked;

	slen = strtox(outbuf, HTTP_RESPONSE_JSON);
	str_code_to_html("{" JSONQUOTE("on") ":");
	bool_to_json(loop_enabled);
	str_code_to_html("," JSONQUOTE("interval") ":");
	itoa_html(loop_interval);
	str_code_to_html("," JSONQUOTE("recover") ":");
	itoa16_html(loop_recover);
	str_code_to_html("," JSONQUOTE("stp") ":");
	bool_to_json(stp_enabled);
	str_code_to_html("," JSONQUOTE("ports") ":[");
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		str_code_to_html("{" JSONQUOTE("port") ":");
		itoa_html(machine.log_to_phys_port[p]);
		blocked = 0;
		if (loop_blocked & PORT_BIT(p))
			blocked = 1;
		str_code_to_html("," JSONQUOTE("blocked") ":");
		bool_to_json(blocked);
		str_code_to_html("," JSONQUOTE("count") ":");
		itoa_html(loop_count[p]);
		str_code_to_html("," JSONQUOTE("left") ":");
		itoa16_html(blocked ? loop_left[p] : 0);
		str_code_to_html("},");
	}
	slen -= 1; /* remove the last comma; the port list is never empty */
	char_to_html(']');
	char_to_html('}');
}
