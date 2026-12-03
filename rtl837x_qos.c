/*
 * Priority classification and queue mapping (QoS) for the RTL837x platform
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "rtl837x_regs.h"
#include "rtl837x_sfr.h"
#include "rtl837x_qos.h"
#include "machine.h"
#include "page_impl.h"

#pragma codeseg BANK4
#pragma constseg BANK4

extern __xdata uint8_t sfr_data[4];
extern __code const struct machine machine;
extern __xdata uint8_t outbuf[TCP_OUTBUF_SIZE];
extern __xdata uint16_t slen;

/* Weight word for table 0, bits 24:0 (spec Feature 5, "Weight words"): one-hot
 * weights, dot1q / port / DSCP, ACL = 2 and SVLAN = 8 in all three. Indexed by
 * trust mode; entry 0 (hw) is restored from qos_hw_weight, not written from here. */
static __code const uint32_t qos_trust_word[4] = { 0, 0x0811201, 0x0811030, 0x0814024 };

/* Nothing is written until a qos command runs; the flag keeps the first saved word. */
static __xdata uint8_t qos_hw_weight[4];
static __xdata uint8_t qos_hw_saved;
static __xdata uint32_t qos_val;
__xdata uint8_t qos_arg[8];


/* Register scratch (sfr_data, from reg_read_m) into qos_val */
static void qos_get(void)
{
	qos_val = ((uint32_t)sfr_data[0] << 24) | ((uint32_t)sfr_data[1] << 16) |
		  ((uint32_t)sfr_data[2] << 8) | sfr_data[3];
}


static void qos_load(uint16_t reg)
{
	reg_read_m(reg);
	qos_get();
}


static void qos_store(uint16_t reg)
{
	REG_SET(reg, qos_val);
}


/* Set a 3-bit field; the bits outside it keep the value that was read */
static void qos_field(uint8_t shift, uint8_t val)
{
	qos_val = (qos_val & ~((uint32_t)7 << shift)) | ((uint32_t)(val & 7) << shift);
}


void qos_trust_set(__xdata uint8_t mode) __banked
{
	static __xdata uint8_t i;

	if (mode == QOS_TRUST_HW) {
		if (!qos_hw_saved)
			return;
		for (i = 0; i < 4; i++)
			sfr_data[i] = qos_hw_weight[i];
		reg_write_m(RTL837X_QOS_PRI_WEIGHT);
		return;
	}
	reg_read_m(RTL837X_QOS_PRI_WEIGHT);
	if (!qos_hw_saved) {
		for (i = 0; i < 4; i++)
			qos_hw_weight[i] = sfr_data[i];
		qos_hw_saved = 1;
	}
	qos_get();
	/* bits 31:25 belong to other settings and are kept */
	qos_val = (qos_val & 0xfe000000UL) | qos_trust_word[mode];
	qos_store(RTL837X_QOS_PRI_WEIGHT);
}


/* Default priority of a logical port, 3 bits at port * 3. The SDK writes both
 * PORT_PRI and PORT_PRI_DUP (spec Feature 5, open item 4 checks read-back). */
void qos_port_pri_set(__xdata uint8_t port, __xdata uint8_t pri) __banked
{
	qos_load(RTL837X_QOS_PORT_PRI);
	qos_field(port * 3, pri);
	qos_store(RTL837X_QOS_PORT_PRI);

	qos_load(RTL837X_QOS_PORT_PRI_DUP);
	qos_field(port * 3, pri);
	qos_store(RTL837X_QOS_PORT_PRI_DUP);
}


/* 802.1p: priority of PCP i in the 3-bit field at 4 * i */
static void qos_map_1p(void)
{
	static __xdata uint8_t i;

	qos_load(RTL837X_QOS_DOT1Q_PRI_REMAP);
	for (i = 0; i < 8; i++)
		qos_field(i * 4, qos_arg[i]);
	qos_store(RTL837X_QOS_DOT1Q_PRI_REMAP);
}


/* DSCP code point d (0-63) is in register d / 10 at field (d % 10) * 3. Class c
 * (code points 8c..8c+7) takes qos_arg[c]. The last register holds only four
 * code points, so it is read first and the other fields stay as they were. */
static void qos_map_dscp(void)
{
	static __xdata uint8_t r, k;

	for (r = 0; r < 7; r++) {
		qos_load(RTL837X_QOS_PRI_SEL_REMAP_DSCP + 4 * r);
		for (k = 0; k < 10 && r * 10 + k < 64; k++)
			qos_field(k * 3, qos_arg[(r * 10 + k) >> 3]);
		qos_store(RTL837X_QOS_PRI_SEL_REMAP_DSCP + 4 * r);
	}
}


/* Queue of priority i: 3-bit field at 4 * i, written to every machine port */
static void qos_map_queue(void)
{
	static __xdata uint8_t p, i;

	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		qos_load(RTL837X_QOS_QID_TO_PRI + 4 * p);
		for (i = 0; i < 8; i++)
			qos_field(i * 4, qos_arg[i]);
		qos_store(RTL837X_QOS_QID_TO_PRI + 4 * p);
	}
}


void qos_map_set(uint8_t which) __banked
{
	if (which == QOS_MAP_1P)
		qos_map_1p();
	else if (which == QOS_MAP_DSCP)
		qos_map_dscp();
	else
		qos_map_queue();
}


/* Prints the raw register word "0x" + 8 hex digits and a newline */
static void qos_print_reg(uint16_t reg)
{
	static __xdata uint8_t i;

	reg_read_m(reg);
	print_string("0x");
	for (i = 0; i < 4; i++)
		print_byte(sfr_data[i]);
	print_string("\n");
}


void qos_show(void) __banked
{
	static __xdata uint8_t p;

	print_string("Priority source (weight 0): ");
	qos_print_reg(RTL837X_QOS_PRI_WEIGHT);
	print_string("Port weight select: ");
	qos_print_reg(RTL837X_QOS_PORT_WEIGHT_SEL);
	print_string("Port priority: ");
	qos_print_reg(RTL837X_QOS_PORT_PRI);
	print_string("802.1p map: ");
	qos_print_reg(RTL837X_QOS_DOT1Q_PRI_REMAP);
	for (p = 0; p < 7; p++) {
		print_string("DSCP map word ");
		itoa(p);
		print_string(": ");
		qos_print_reg(RTL837X_QOS_PRI_SEL_REMAP_DSCP + 4 * p);
	}
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		print_string("Queue map, port ");
		print_phys_port(p);
		print_string(": ");
		qos_print_reg(RTL837X_QOS_QID_TO_PRI + 4 * p);
	}
}


/* One register as a quoted JSON word: "0x" + 8 hex digits */
static void qos_reg_html(uint16_t reg)
{
	reg_read_m(reg);
	char_to_html('"');
	char_to_html('0');
	char_to_html('x');
	byte_to_html(sfr_data[0]);
	byte_to_html(sfr_data[1]);
	byte_to_html(sfr_data[2]);
	byte_to_html(sfr_data[3]);
	char_to_html('"');
}


void send_qos(void) __banked
{
	static __xdata uint8_t i, p;

	slen = strtox(outbuf, HTTP_RESPONSE_JSON);
	str_code_to_html("{" JSONQUOTE("w") ":");
	qos_reg_html(RTL837X_QOS_PRI_WEIGHT);
	str_code_to_html("," JSONQUOTE("sel") ":");
	qos_reg_html(RTL837X_QOS_PORT_WEIGHT_SEL);
	str_code_to_html("," JSONQUOTE("pp") ":");
	qos_reg_html(RTL837X_QOS_PORT_PRI);
	str_code_to_html("," JSONQUOTE("p1") ":");
	qos_reg_html(RTL837X_QOS_DOT1Q_PRI_REMAP);
	str_code_to_html("," JSONQUOTE("dscp") ":[");
	for (i = 0; i < 7; i++) {
		if (i)
			char_to_html(',');
		qos_reg_html(RTL837X_QOS_PRI_SEL_REMAP_DSCP + 4 * i);
	}
	str_code_to_html("]," JSONQUOTE("ports") ":[");
	for (p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++) {
		if (p != MACHINE_MIN_PORT)
			char_to_html(',');
		str_code_to_html("{" JSONQUOTE("port") ":");
		itoa_html(machine.log_to_phys_port[p]);
		/* the page needs the logical index to pick the port's field in "pp" */
		str_code_to_html("," JSONQUOTE("log") ":");
		itoa_html(p);
		str_code_to_html("," JSONQUOTE("q") ":");
		qos_reg_html(RTL837X_QOS_QID_TO_PRI + 4 * p);
		char_to_html('}');
	}
	str_code_to_html("]}");
}
