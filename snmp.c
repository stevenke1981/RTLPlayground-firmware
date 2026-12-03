/*
 * SNMP v1/v2c agent for the RTL837x platform, read-only: GET, GETNEXT and
 * GETBULK (answered as GETNEXT) over MIB-II system and interfaces (ifTable)
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "rtl837x_regs.h"
#include "rtl837x_sfr.h"
#include "rtl837x_port.h"
#include "machine.h"
#include "uip/uip.h"
#include "version.h"
#include "snmp.h"

#pragma codeseg BANK4
#pragma constseg BANK4

extern __xdata uint8_t sfr_data[4];
extern __code const struct machine machine;

/* The request is copied to uip_appdata + SNMP_REQ_OFS; the reply is built from
 * offset 0. Both fit: the reply is at most SNMP_REPLY_MAX bytes. */
#define SNMP_REQ_OFS		512
#define SNMP_REQ_MIN		20
#define SNMP_REQ_MAX		480
#define SNMP_REPLY_MAX		480
#define SNMP_MAX_VARBIND	16
#define SNMP_IF_PHYS_MAX	9	/* physical port numbers on every board in machine/pcb run 1..9 */
#define SNMP_IF_COLS		12
#define SNMP_OBJ_COUNT		(7 + SNMP_IF_COLS * SNMP_IF_PHYS_MAX)
#define SNMP_NONE		0xff

#define RQ	((__xdata uint8_t *)uip_appdata + SNMP_REQ_OFS)
#define RP	((__xdata uint8_t *)uip_appdata)
#define UDPH	((__xdata struct uip_udpip_hdr *)&uip_buf[UIP_LLH_LEN])

/* PDU tags (RFC 3416) and BER tags */
#define SNMP_PDU_GET		0xa0
#define SNMP_PDU_GETNEXT	0xa1
#define SNMP_PDU_RESPONSE	0xa2
#define SNMP_PDU_SET		0xa3
#define SNMP_PDU_GETBULK	0xa5
#define BER_INT			0x02
#define BER_STR			0x04
#define BER_OID			0x06
#define BER_SEQ			0x30
#define BER_COUNTER		0x41
#define BER_GAUGE		0x42
#define BER_TICKS		0x43
#define BER_NOSUCH_OBJ		0x80
#define BER_END_OF_MIB		0x82

/* error-status values (RFC 1157 / RFC 3416) */
#define SNMP_ERR_NONE		0
#define SNMP_ERR_TOOBIG		1
#define SNMP_ERR_NOSUCHNAME	2
#define SNMP_ERR_NOTWRITABLE	17

/* varbind list handling for error replies */
#define LIST_ECHO		1	/* copy the request's varbind list unchanged */
#define LIST_EMPTY		2

/* ifEntry columns served, in OID order (RFC 1213) */
static __code const uint8_t snmp_if_cols[SNMP_IF_COLS] = { 1, 2, 3, 5, 6, 8, 10, 11, 14, 16, 17, 20 };
static __code const uint8_t snmp_oid_prefix[5] = { 0x2b, 0x06, 0x01, 0x02, 0x01 };	/* 1.3.6.1.2.1 */
static __code const char snmp_descr_pre[] = "RTLPlayground ";
static __code const char snmp_port_pre[] = "Port ";

__xdata uint8_t snmp_enabled = 0;
__xdata uint8_t snmp_comm_len = 6;
__xdata char snmp_community[SNMP_COMM_MAX + 1] = "public";

static __xdata struct uip_udp_conn * __xdata snmp_conn = 0;
static __xdata uint8_t snmp_reply = 0;		/* a reply pins the peer until the next poll */
static __xdata uip_ipaddr_t snmp_any;		/* 0.0.0.0: accept any peer */

/* Decoder and encoder state. In XRAM, not on the stack: the request and the reply
 * are built one element at a time and every helper shares these cursors. */
static __xdata struct snmp_msg {
	uint16_t len;			/* request length */
	uint16_t pos;			/* read cursor */
	uint16_t end;			/* end of the element being read */
	uint16_t val;			/* value offset of the last TLV read */
	uint16_t vlen;			/* value length of the last TLV read */
	uint16_t lstart, lend;		/* varbind list content */
	uint16_t k;			/* copy loop counter */
	uint16_t vbnext;		/* start of the varbind after the current one */
	uint16_t rid_ofs, rid_len;	/* request-id TLV, copied into the reply */
	uint16_t vbl_ofs, vbl_len;	/* whole varbind list TLV, echoed in error replies */
	uint16_t oid_ofs, oid_len;	/* request OID of the current varbind */
	uint8_t  tag;
	uint8_t  version;		/* 0 = v1, 1 = v2c */
	uint8_t  pdu;
	uint8_t  nvb;			/* varbinds in the request */
	uint8_t  i;			/* varbind being answered */
	uint8_t  clen;			/* length of the candidate OID in cand */
	uint8_t  cand[10];		/* candidate OID, the one matched last */
	uint16_t wp;			/* reply write cursor */
	uint16_t at_msg, at_pdu, at_list, at_vb;	/* headers to patch */
	uint8_t  full;			/* a write did not fit the reply */
} sm;

/* ---------- decoder: bounds-checked, iterative, fixed depth ---------- */

/* Reads the TLV at sm.pos. Every length is checked against sm.end before it is
 * used. want = 0 accepts any tag. Sets tag, val and vlen. */
static uint8_t ber_tlv(uint8_t want)
{
	uint16_t p = sm.pos;
	uint8_t  t, b;

	if (sm.end - p < 2)
		return 0;
	t = RQ[p];
	if (want && t != want)
		return 0;
	b = RQ[p + 1];
	if (b < 0x80) {
		sm.vlen = b;
		p += 2;
	} else if (b == 0x81 && sm.end - p >= 3) {
		sm.vlen = RQ[p + 2];
		p += 3;
	} else if (b == 0x82 && sm.end - p >= 4) {
		sm.vlen = ((uint16_t)RQ[p + 2] << 8) | RQ[p + 3];
		p += 4;
	} else {
		return 0;
	}
	if (sm.vlen > sm.end - p)
		return 0;
	sm.tag = t;
	sm.val = p;
	return 1;
}

static void ber_skip(void)
{
	sm.pos = sm.val + sm.vlen;
}

static void ber_enter(void)
{
	sm.pos = sm.val;
	sm.end = sm.val + sm.vlen;
}

/* INTEGER of 1 to 4 bytes (request-id, error-status, error-index, and the
 * GETBULK fields). Steps over it. */
static uint8_t ber_int(void)
{
	if (!ber_tlv(BER_INT) || sm.vlen < 1 || sm.vlen > 4)
		return 0;
	ber_skip();
	return 1;
}

static uint8_t community_ok(void)
{
	uint8_t i;

	if (sm.vlen != snmp_comm_len)
		return 0;
	for (i = 0; i < snmp_comm_len; i++)
		if (RQ[sm.val + i] != (uint8_t)snmp_community[i])
			return 0;
	return 1;
}

/* Reads the varbind at sm.pos: SEQUENCE { OID, value }, value being any TLV.
 * Leaves the OID in oid_ofs/oid_len and moves pos past the varbind. */
static uint8_t vb_read(void)
{
	sm.end = sm.lend;
	if (!ber_tlv(BER_SEQ))
		return 0;
	sm.vbnext = sm.val + sm.vlen;
	sm.pos = sm.val;
	sm.end = sm.vbnext;
	if (!ber_tlv(BER_OID) || sm.vlen == 0)
		return 0;
	sm.oid_ofs = sm.val;
	sm.oid_len = sm.vlen;
	ber_skip();
	if (!ber_tlv(0) || sm.val + sm.vlen != sm.end)
		return 0;
	sm.pos = sm.vbnext;
	sm.end = sm.lend;
	return 1;
}

/* Checks every varbind once, so the answer pass can trust the list. */
static uint8_t vb_scan(void)
{
	sm.pos = sm.lstart;
	sm.nvb = 0;
	while (sm.pos < sm.lend) {
		if (!vb_read())
			return 0;
		sm.nvb++;
	}
	return 1;
}

static uint8_t pdu_ok(void)
{
	if (sm.pdu == SNMP_PDU_GET || sm.pdu == SNMP_PDU_GETNEXT || sm.pdu == SNMP_PDU_SET)
		return 1;
	if (sm.pdu == SNMP_PDU_GETBULK && sm.version)	/* GetBulk is v2c only */
		return 1;
	return 0;
}

/* Parses the whole datagram in the request copy. Returns 0 to drop it silently:
 * bad structure, wrong community, unknown version or PDU. */
static uint8_t snmp_decode(void)
{
	sm.pos = 0;
	sm.end = sm.len;
	if (!ber_tlv(BER_SEQ) || sm.val + sm.vlen != sm.len)
		return 0;
	ber_enter();

	if (!ber_tlv(BER_INT) || sm.vlen != 1 || RQ[sm.val] > 1)
		return 0;
	sm.version = RQ[sm.val];
	ber_skip();

	if (!ber_tlv(BER_STR) || !community_ok())
		return 0;
	ber_skip();

	if (!ber_tlv(0) || sm.val + sm.vlen != sm.end)
		return 0;
	sm.pdu = sm.tag;
	if (!pdu_ok())
		return 0;
	ber_enter();

	sm.rid_ofs = sm.pos;
	if (!ber_int())
		return 0;
	sm.rid_len = sm.pos - sm.rid_ofs;

	/* error-status and error-index, or non-repeaters and max-repetitions */
	if (!ber_int() || !ber_int())
		return 0;

	sm.vbl_ofs = sm.pos;
	if (!ber_tlv(BER_SEQ) || sm.val + sm.vlen != sm.end)
		return 0;
	sm.vbl_len = sm.val + sm.vlen - sm.vbl_ofs;
	sm.lstart = sm.val;
	sm.lend = sm.val + sm.vlen;
	return vb_scan();
}

/* ---------- encoder: every write is checked against SNMP_REPLY_MAX ---------- */

static void enc_u8(uint8_t b)
{
	if (sm.wp < SNMP_REPLY_MAX)
		RP[sm.wp++] = b;
	else
		sm.full = 1;
}

static void enc_len(uint16_t n)
{
	if (n < 0x80) {
		enc_u8((uint8_t)n);
	} else if (n < 0x100) {
		enc_u8(0x81);
		enc_u8((uint8_t)n);
	} else {
		enc_u8(0x82);
		enc_u8((uint8_t)(n >> 8));
		enc_u8((uint8_t)n);
	}
}

static void enc_bytes(__xdata const uint8_t *src, __xdata uint16_t n)
{
	for (sm.k = 0; sm.k < n; sm.k++)
		enc_u8(src[sm.k]);
}

/* Writes a __code string, at most max bytes, stopping at NUL. */
static void enc_code(__code const char *s, __xdata uint8_t max)
{
	uint8_t i;

	for (i = 0; i < max && s[i]; i++)
		enc_u8((uint8_t)s[i]);
}

static uint8_t code_len(__code const char *s, uint8_t max)
{
	uint8_t i;

	for (i = 0; i < max && s[i]; i++)
		;
	return i;
}

/* Unsigned INTEGER, Counter, Gauge or TimeTicks in minimal big-endian form. */
static void enc_uint(uint8_t tag, __xdata uint32_t v)
{
	/* static: values kept across enc_u8() would take direct RAM */
	static __xdata uint8_t t, n, i;
	static __xdata uint8_t be[4];	/* v, most significant byte first */

	t = tag;
	be[0] = v >> 24;
	be[1] = v >> 16;
	be[2] = v >> 8;
	be[3] = v;
	n = 4;
	while (n > 1 && be[4 - n] == 0)
		n--;
	if (be[4 - n] & 0x80)	/* a set top bit reads as negative: add a zero octet */
		n++;
	enc_u8(t);
	enc_u8(n);
	for (i = n; i > 0; i--)
		enc_u8(i > 4 ? 0 : be[4 - i]);
}

/* Opens a constructed element with a 3-byte length; returns its offset for patch(). */
static uint16_t enc_open(uint8_t tag)
{
	uint16_t at = sm.wp;

	enc_u8(tag);
	enc_u8(0x82);
	enc_u8(0);
	enc_u8(0);
	return at;
}

static void patch(uint16_t at)
{
	uint16_t n;

	if (sm.full)
		return;
	n = sm.wp - (at + 4);
	RP[at + 2] = (uint8_t)(n >> 8);
	RP[at + 3] = (uint8_t)n;
}

/* ---------- MIB ---------- */

/* Encodes candidate object n into sm.cand. Returns its length, or 0 when the
 * object does not exist (an ifIndex with no port behind it). */
static uint8_t mib_oid(uint8_t n)
{
	uint8_t i, port;

	for (i = 0; i < 5; i++)
		sm.cand[i] = snmp_oid_prefix[i];
	if (n < 6) {				/* system.col.0 */
		sm.cand[5] = 1;
		sm.cand[6] = n + 1;
		sm.cand[7] = 0;
		return 8;
	}
	if (n == 6) {				/* interfaces.ifNumber.0 */
		sm.cand[5] = 2;
		sm.cand[6] = 1;
		sm.cand[7] = 0;
		return 8;
	}
	port = (n - 7) % SNMP_IF_PHYS_MAX + 1;
	if (phys_to_log_port(port) < 0)
		return 0;
	sm.cand[5] = 2;				/* interfaces.ifTable.ifEntry.col.ifIndex */
	sm.cand[6] = 2;
	sm.cand[7] = 1;
	sm.cand[8] = snmp_if_cols[(n - 7) / SNMP_IF_PHYS_MAX];
	sm.cand[9] = port;
	return 10;
}

/* 1 when the candidate in sm.cand answers the request OID: equal for GET, the
 * first one above it for GETNEXT. Encoded arcs here are all below 0x80, so
 * bytewise order is numeric order; a longer encoding in the request has a byte
 * at or above 0x80 and sorts after every arc used here. */
static uint8_t oid_match(uint8_t next)
{
	uint16_t n = sm.clen < sm.oid_len ? sm.clen : sm.oid_len;
	uint16_t i;
	uint8_t a, b;

	for (i = 0; i < n; i++) {
		a = sm.cand[i];
		b = RQ[sm.oid_ofs + i];
		if (a != b) {
			if (next && a > b)
				return 1;
			return 0;
		}
	}
	if (next) {
		if (sm.clen > sm.oid_len)
			return 1;
	} else if (sm.clen == sm.oid_len) {
		return 1;
	}
	return 0;
}

static uint8_t mib_find(uint8_t next)
{
	uint8_t n;

	for (n = 0; n < SNMP_OBJ_COUNT; n++) {
		sm.clen = mib_oid(n);
		if (sm.clen && oid_match(next))
			return n;
	}
	return SNMP_NONE;
}

static uint32_t reg_value(uint16_t reg)
{
	reg_read_m(reg);
	return ((uint32_t)sfr_data[0] << 24) | ((uint32_t)sfr_data[1] << 16) |
	       ((uint32_t)sfr_data[2] << 8) | sfr_data[3];
}

/* One port counter, low or high word (STAT_GET fetches the 64-bit value). */
static uint32_t mib_stat(uint8_t cnt, __xdata uint8_t log, __xdata uint8_t high)
{
	STAT_GET(cnt, log);
	return reg_value(high ? RTL837X_STAT_V_HIGH : RTL837X_STAT_V_LOW);
}

/* ifSpeed from the link-speed nibble, as linkspeed_to_json() (httpd/page_impl.c). */
static uint32_t mib_speed(uint8_t log)
{
	uint8_t b, sp;

	if (!((port_link_mask() >> log) & 1))
		return 0;
	reg_read_m(log < 8 ? RTL837X_REG_LINKS : RTL837X_REG_LINKS_89);
	b = sfr_data[3 - ((log & 7) >> 1)];
	sp = (log & 1) ? (b >> 4) : (b & 0x0f);
	switch (sp) {
	case 0:	return 10000000UL;
	case 1:	return 100000000UL;
	case 2:	return 1000000000UL;
	case 3:	return 500000000UL;
	case 5:	return 2500000000UL;
	case 4:
	case 6:	return 0xffffffffUL;	/* 5G and 10G do not fit a Gauge32 */
	default:	return 0;
	}
}

static uint8_t if_count(void)
{
	uint8_t p, n = 0;

	for (p = 1; p <= SNMP_IF_PHYS_MAX; p++)
		if (phys_to_log_port(p) >= 0)
			n++;
	return n;
}

static void mib_put_sys(uint8_t col)
{
	uint16_t n;
	uint8_t  mlen = sizeof(machine.machine_name);

	switch (col) {
	case 0:		/* sysDescr */
		n = sizeof(snmp_descr_pre) - 1 + sizeof(VERSION_SW) - 1 + 1 + code_len(machine.machine_name, mlen);
		enc_u8(BER_STR);
		enc_len(n);
		enc_code(snmp_descr_pre, sizeof(snmp_descr_pre) - 1);
		enc_code(VERSION_SW, sizeof(VERSION_SW) - 1);
		enc_u8(' ');
		enc_code(machine.machine_name, mlen);
		break;
	case 1:		/* sysObjectID: zeroDotZero */
		enc_u8(BER_OID);
		enc_u8(1);
		enc_u8(0);
		break;
	case 2:		/* sysUpTime, hundredths of a second */
		enc_uint(BER_TICKS, reg_value(RTL837X_REG_SEC_COUNTER) * 100UL);
		break;
	case 3:		/* sysContact, empty */
		enc_u8(BER_STR);
		enc_u8(0);
		break;
	case 4:		/* sysName */
		n = strlen_x(hostname);
		enc_u8(BER_STR);
		enc_len(n);
		enc_bytes((__xdata const uint8_t *)hostname, n);
		break;
	default:	/* sysLocation, empty */
		enc_u8(BER_STR);
		enc_u8(0);
		break;
	}
}

static void mib_put_if(uint8_t col, __xdata uint8_t port)
{
	uint8_t log = (uint8_t)phys_to_log_port(port);
	uint8_t nlen = 0, k;

	switch (col) {
	case 1:		/* ifIndex */
		enc_uint(BER_INT, port);
		break;
	case 2:		/* ifDescr: "Port <n>" and the port name when set */
		while (nlen < PORT_NAME_SIZE && port_names[log][nlen])
			nlen++;
		enc_u8(BER_STR);
		enc_len(6 + (nlen ? 1 + nlen : 0));
		enc_code(snmp_port_pre, sizeof(snmp_port_pre) - 1);
		enc_u8('0' + port);
		if (nlen) {
			enc_u8(' ');
			enc_bytes((__xdata const uint8_t *)port_names[log], nlen);
		}
		break;
	case 3:		/* ifType: ethernetCsmacd */
		enc_uint(BER_INT, 6);
		break;
	case 5:		/* ifSpeed */
		enc_uint(BER_GAUGE, mib_speed(log));
		break;
	case 6:		/* ifPhysAddress */
		enc_u8(BER_STR);
		enc_u8(6);
		enc_bytes((__xdata const uint8_t *)uip_ethaddr.addr, 6);
		break;
	case 8:		/* ifOperStatus: up(1) / down(2) */
		k = (port_link_mask() >> log) & 1;
		enc_uint(BER_INT, k ? 1 : 2);
		break;
	case 10:	/* ifInOctets */
		enc_uint(BER_COUNTER, mib_stat(0, log, 0));
		break;
	case 11:	/* ifInUcastPkts */
		enc_uint(BER_COUNTER, mib_stat(2, log, 0));
		break;
	case 14:	/* ifInErrors: RX errors are the high word of counter 48 */
		enc_uint(BER_COUNTER, mib_stat(STAT_COUNTER_ERR_PKTS, log, 1));
		break;
	case 16:	/* ifOutOctets */
		enc_uint(BER_COUNTER, mib_stat(1, log, 0));
		break;
	case 17:	/* ifOutUcastPkts */
		enc_uint(BER_COUNTER, mib_stat(5, log, 0));
		break;
	default:	/* 20 ifOutErrors: TX errors are the low word of counter 48 */
		enc_uint(BER_COUNTER, mib_stat(STAT_COUNTER_ERR_PKTS, log, 0));
		break;
	}
}

/* Value of the object the last mib_find() matched */
static void mib_put_value(uint8_t n)
{
	if (n < 6)
		mib_put_sys(n);
	else if (n == 6)
		enc_uint(BER_INT, if_count());
	else
		mib_put_if(snmp_if_cols[(n - 7) / SNMP_IF_PHYS_MAX], (n - 7) % SNMP_IF_PHYS_MAX + 1);
}

/* ---------- replies ---------- */

static void snmp_head(uint8_t status, __xdata uint8_t index)
{
	sm.wp = 0;
	sm.full = 0;
	sm.at_msg = enc_open(BER_SEQ);
	enc_uint(BER_INT, sm.version);
	enc_u8(BER_STR);
	enc_u8(snmp_comm_len);
	enc_bytes((__xdata const uint8_t *)snmp_community, snmp_comm_len);
	sm.at_pdu = enc_open(SNMP_PDU_RESPONSE);
	enc_bytes(RQ + sm.rid_ofs, sm.rid_len);
	enc_uint(BER_INT, status);
	enc_uint(BER_INT, index);
}

static uint16_t snmp_error(uint8_t status, __xdata uint8_t index, __xdata uint8_t list)
{
	snmp_head(status, index);
	if (list == LIST_ECHO) {
		enc_bytes(RQ + sm.vbl_ofs, sm.vbl_len);
	} else {
		enc_u8(BER_SEQ);
		enc_u8(0);
	}
	patch(sm.at_pdu);
	patch(sm.at_msg);
	return sm.wp;
}

/* Writes the request OID back (noSuchObject / endOfMibView, or the v1 error) */
static void enc_request_oid(void)
{
	enc_u8(BER_OID);
	enc_len(sm.oid_len);
	enc_bytes(RQ + sm.oid_ofs, sm.oid_len);
}

static uint16_t snmp_answer(void)
{
	uint8_t n, next = 0;

	if (sm.pdu != SNMP_PDU_GET)	/* GETNEXT and GETBULK; a comparison is not kept across calls */
		next = 1;
	snmp_head(SNMP_ERR_NONE, 0);
	sm.at_list = enc_open(BER_SEQ);
	sm.pos = sm.lstart;
	for (sm.i = 0; sm.i < sm.nvb; sm.i++) {
		if (!vb_read())
			break;
		n = mib_find(next);
		if (n == SNMP_NONE && !sm.version)
			return snmp_error(SNMP_ERR_NOSUCHNAME, sm.i + 1, LIST_ECHO);
		sm.at_vb = enc_open(BER_SEQ);
		if (n == SNMP_NONE) {
			enc_request_oid();
			enc_u8(next ? BER_END_OF_MIB : BER_NOSUCH_OBJ);
			enc_u8(0);
		} else {
			enc_u8(BER_OID);
			enc_u8(sm.clen);
			enc_bytes(sm.cand, sm.clen);
			mib_put_value(n);
		}
		patch(sm.at_vb);
		if (sm.full)
			break;
	}
	patch(sm.at_list);
	patch(sm.at_pdu);
	patch(sm.at_msg);
	return sm.wp;
}

static uint16_t snmp_build(void)
{
	uint16_t n;

	if (sm.nvb > SNMP_MAX_VARBIND)
		n = snmp_error(SNMP_ERR_TOOBIG, 0, LIST_EMPTY);
	else if (sm.pdu == SNMP_PDU_SET)
		n = snmp_error(sm.version ? SNMP_ERR_NOTWRITABLE : SNMP_ERR_NOSUCHNAME, 1, LIST_ECHO);
	else
		n = snmp_answer();
	if (sm.full)
		n = snmp_error(SNMP_ERR_TOOBIG, 0, LIST_EMPTY);
	return n;
}

/* Handles one datagram already in uip_appdata. Returns the reply length, 0 = none. */
static uint16_t snmp_request(void)
{
	uint16_t len = uip_datalen();

	if (len < SNMP_REQ_MIN || len > SNMP_REQ_MAX)
		return 0;
	memcpy(RQ, uip_appdata, len);
	sm.len = len;
	if (!snmp_decode())
		return 0;
	return snmp_build();
}

/* ---------- uIP glue ---------- */

uint8_t snmp_start(void) __banked
{
	if (snmp_conn)
		return 1;
	uip_ipaddr(&snmp_any, 0, 0, 0, 0);
	snmp_conn = uip_udp_new(&snmp_any, 0);
	if (!snmp_conn)
		return 0;
	uip_udp_bind(snmp_conn, HTONS(SNMP_PORT));
	snmp_reply = 0;
	snmp_enabled = 1;
	return 1;
}

void snmp_stop(void) __banked
{
	if (snmp_conn) {
		uip_udp_remove(snmp_conn);
		snmp_conn = 0;
	}
	snmp_reply = 0;
	snmp_enabled = 0;
}

void snmp_callback(uint16_t lport) __banked
{
	uint16_t n;

	if (!snmp_conn || lport != snmp_conn->lport)
		return;
	if (!uip_newdata()) {
		/* poll after a reply: listen to any peer again */
		if (snmp_reply) {
			uip_ipaddr_copy(snmp_conn->ripaddr, snmp_any);
			snmp_conn->rport = 0;
			snmp_reply = 0;
		}
		return;
	}
	n = snmp_request();
	if (!n)
		return;
	uip_ipaddr_copy(snmp_conn->ripaddr, UDPH->srcipaddr);
	snmp_conn->rport = UDPH->srcport;
	snmp_reply = 1;
	uip_udp_send(n);
}
