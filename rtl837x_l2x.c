/*
 * Static L2 entries, MAC ageing time and port security of the RTL837x platform:
 * ageing and limit register access, the port security engine and the JSON
 * sender for the web UI
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_sfr.h"
#include "rtl837x_common.h"
#include "rtl837x_regs.h"
#include "rtl837x_port.h"
#include "rtl837x_l2x.h"
#include "machine.h"
#include "page_impl.h"
#include "uip.h"

#pragma codeseg BANK4
#pragma constseg BANK4

extern __xdata uint8_t outbuf[TCP_OUTBUF_SIZE];
extern __xdata uint16_t slen;
extern __xdata uint8_t sfr_data[4];
extern __code const struct machine machine;

/* Limit and count fields: bits 12:0 of the per-port registers (rtl837x_regs.h L2_LRN_PORT_CNT_MASK) */
#define PSEC_FIELD_MASK		0x1fff

__xdata uint16_t psec_on = 0;
__xdata uint16_t psec_full = 0;


/** The ageing register as written by l2x_age_raw_set(): seconds * 5, bits 15:0 */
uint16_t l2x_age_raw_get(void) __banked
{
	reg_read_m(RTL837X_L2_AGE_CTRL);
	return ((uint16_t)sfr_data[2] << 8) | sfr_data[3];
}


/** Keep the upper 16 bits of the register, replace bits 15:0 */
void l2x_age_raw_set(__xdata uint16_t raw) __banked
{
	reg_read_m(RTL837X_L2_AGE_CTRL);
	sfr_data[2] = raw >> 8;
	sfr_data[3] = raw;
	reg_write_m(RTL837X_L2_AGE_CTRL);
}


/* The low 16 bits of the last reg_read(): SFR_DATA_8 and SFR_DATA_0 are the
 * bytes SFR_DATA_U16 aliases. Spelled out because the host mock does not
 * model the 16-bit alias (test/hw_mock.c). */
static uint16_t psec_read16(void)
{
	return ((uint16_t)SFR_DATA_8 << 8) | SFR_DATA_0;
}


/* Limit of a port as the chip holds it; the boot value is PSEC_LIMIT_OFF */
static uint16_t psec_limit_get(uint8_t port)
{
	reg_read(RTL837X_L2_LRN_PORT_CONSTRAINT + ((uint16_t)port << 2));
	return psec_read16() & PSEC_FIELD_MASK;
}


/* Addresses learned on a port, as the chip counts them */
static uint16_t psec_count_get(uint8_t port)
{
	reg_read(RTL837X_L2_LRN_PORT_CONSTRT_CNT + ((uint16_t)port << 2));
	return psec_read16() & PSEC_FIELD_MASK;
}


/* Action register bits 1:0; the meaning of each value is still unverified on hardware */
static uint8_t psec_act_get(void)
{
	reg_read_m(RTL837X_L2_LRN_PORT_CONSTRT_ACT);
	return sfr_data[3] & 3;
}


/* psec <port> <limit>|off: the limit is written and the port's learned entries
 * are flushed so its count restarts. The caller has validated port and limit. */
void psec_limit_set(__xdata uint8_t port, __xdata uint16_t limit) __banked
{
	REG_SET(RTL837X_L2_LRN_PORT_CONSTRAINT + ((uint16_t)port << 2), limit);
	if (limit < PSEC_LIMIT_OFF)
		psec_on |= PORT_BIT(port);
	else
		psec_on &= ~PORT_BIT(port);
	psec_full &= ~PORT_BIT(port);
	port_l2_forget_port(port);
}


/* Read-modify-write of bits 1:0 only. Not called from the CLI until the
 * action is verified on hardware (spec Feature 6, experiment 2). */
void psec_action_set(uint8_t act) __banked
{
	reg_read_m(RTL837X_L2_LRN_PORT_CONSTRT_ACT);
	sfr_data[3] = (sfr_data[3] & 0xfc) | (act & 3);
	reg_write_m(RTL837X_L2_LRN_PORT_CONSTRT_ACT);
}


/* Once per second from handle_tick(), only while psec_on is set (the caller tests it).
 * A port logs once when its count reaches its limit and re-arms when it falls below. */
void psec_tick(void) __banked
{
	static __xdata uint8_t p;
	static __xdata uint16_t limit, count;

	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		if (!(psec_on & PORT_BIT(p)))
			continue;
		limit = psec_limit_get(p);
		count = psec_count_get(p);
		if (count < limit) {
			psec_full &= ~PORT_BIT(p);
			continue;
		}
		if (psec_full & PORT_BIT(p))
			continue;
		psec_full |= PORT_BIT(p);
		print_string("PSEC: port ");
		print_phys_port(p);
		print_string(" reached its limit of ");
		itoa_short(limit);
		print_string(" addresses\n");
	}
}


/* psec with no argument */
void psec_show(void) __banked
{
	static __xdata uint8_t p;
	static __xdata uint16_t limit;

	print_string("Port security: action register ");
	itoa_short(psec_act_get());
	print_string("\n");
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		limit = psec_limit_get(p);
		print_string("port ");
		print_phys_port(p);
		print_string(" limit ");
		if (limit >= PSEC_LIMIT_OFF)
			print_string("off");
		else
			itoa_short(limit);
		print_string(", learned ");
		itoa_short(psec_count_get(p));
		if (psec_full & PORT_BIT(p))
			print_string(" (limit reached)");
		print_string("\n");
	}
}


/* ,"psec":{"act":<0-3>,"ports":[...]} for /l2cfg.json; limit and count are the raw register fields */
static void psec_json(void)
{
	static __xdata uint8_t p;
	static __xdata uint8_t full;
	static __xdata uint16_t limit, count;

	str_code_to_html("," JSONQUOTE("psec") ":{" JSONQUOTE("act") ":");
	itoa_html(psec_act_get());
	str_code_to_html("," JSONQUOTE("ports") ":[");
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		limit = psec_limit_get(p);
		count = psec_count_get(p);
		/* a plain uint8_t: a "!= 0" test here would take a bit spill slot */
		full = 0;
		if (psec_full & PORT_BIT(p))
			full = 1;
		str_code_to_html("{" JSONQUOTE("port") ":");
		itoa_html(machine.log_to_phys_port[p]);
		str_code_to_html("," JSONQUOTE("limit") ":");
		itoa16_html(limit);
		str_code_to_html("," JSONQUOTE("count") ":");
		itoa16_html(count);
		str_code_to_html("," JSONQUOTE("full") ":");
		bool_to_json(full);
		str_code_to_html("},");
	}
	slen -= 1; /* remove the last comma; the port list is never empty */
	char_to_html(']');
	char_to_html('}');
}


/** GET /l2cfg.json: {"age":<seconds>,"ageraw":"0x<whole register>","psec":{...}} */
void send_l2cfg(void) __banked
{
	/* static: a local kept across the calls below would take a spill slot
	 * in internal RAM (doc/internal-ram.md) */
	static __xdata uint8_t reg[4];

	l2x_age_raw_get();
	memcpy(reg, sfr_data, 4);
	slen = strtox(outbuf, HTTP_RESPONSE_JSON);
	str_code_to_html("{" JSONQUOTE("age") ":");
	itoa16_html((((uint16_t)reg[2] << 8) | reg[3]) / L2X_AGE_RAW_PER_S);
	str_code_to_html("," JSONQUOTE("ageraw") ":\"0x");
	byte_to_html(reg[0]);
	byte_to_html(reg[1]);
	byte_to_html(reg[2]);
	byte_to_html(reg[3]);
	str_code_to_html("\"");
	psec_json();
	char_to_html('}');
}
