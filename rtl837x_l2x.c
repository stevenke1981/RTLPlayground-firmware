/*
 * Static L2 entries and MAC ageing time of the RTL837x platform: ageing
 * register access and the JSON sender for the web UI
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_sfr.h"
#include "rtl837x_common.h"
#include "rtl837x_regs.h"
#include "rtl837x_l2x.h"
#include "page_impl.h"
#include "uip.h"

#pragma codeseg BANK4
#pragma constseg BANK4

extern __xdata uint8_t outbuf[TCP_OUTBUF_SIZE];
extern __xdata uint16_t slen;
extern __xdata uint8_t sfr_data[4];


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


/** GET /l2cfg.json: {"age":<seconds>,"ageraw":"0x<whole register>"} */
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
	str_code_to_html("\"}");
}
