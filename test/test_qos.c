/*
 * Host test of QoS (rtl837x_qos.c, qos_cli.c). The QoS registers are the
 * simulated register file of hw_mock.c. The register addresses below are
 * the spec's Feature 5 table, written out so the test does not follow the
 * firmware's own defines.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "machine.h"
#include "rtl837x_qos.h"
#include "hw_mock.h"

#define R_PRI_WEIGHT	0x5198
#define R_PORT_SEL	0x51a0
#define R_PORT_PRI	0x5170
#define R_PORT_PRI_DUP	0x674c
#define R_1P		0x5174
#define R_DSCP0		0x5178
#define R_QID0		0x51a4

/* ---------- platform mocks ---------- */

const struct machine machine = {
			   .log_to_phys_port = {5, 1, 2, 3, 4, 6, 7, 8, 9} };
uint8_t outbuf[TCP_OUTBUF_SIZE];	/* the JSON helpers in httpd/html_out.c write here */
uint16_t slen;
uint8_t cmd_buffer[CMD_BUF_SIZE];
uint8_t cmd_words_len;
uint8_t cmd_words_b[15];
uint8_t atoi_results_u8;
uint8_t err_status;

static int verbose = 0;
void print_string(const char *s) { if (verbose) fputs(s, stdout); }
void write_char(char c) { if (verbose) putchar(c); }
void print_byte(uint8_t v) { if (verbose) printf("%02x", v); }
void print_phys_port(uint8_t p) { if (verbose) printf("%d", machine.log_to_phys_port[p]); }
void itoa(uint8_t v) { if (verbose) printf("%d", v); }

uint16_t strtox(uint8_t *dst, const char *s)
{
	size_t n = strlen(s);
	memcpy(dst, s, n);
	return (uint16_t)n;
}

/* Word splitter standing in for cmd_parser.c: words start after a SPACE and
 * keep their SPACE/NUL terminator, as the firmware's cmd_buffer does. */
static void set_cmd(const char *line)
{
	size_t n = strlen(line);

	memcpy(cmd_buffer, line, n);
	cmd_buffer[n] = 0;
	cmd_words_len = 0;
	for (size_t i = 0; i < n; i++)
		if (line[i] != ' ' && (i == 0 || line[i - 1] == ' '))
			cmd_words_b[cmd_words_len++] = (uint8_t)i;
}

uint8_t cmd_compare(uint8_t start, const uint8_t *cmd)
{
	uint8_t i, j;

	if (cmd_words_len == 0 || start > cmd_words_len - 1)
		return 0;
	i = cmd_words_b[start];
	for (j = 0; ; j++, i++) {
		uint8_t c = cmd_buffer[i];

		if (cmd[j] == 0)
			return c == ' ' || c == 0;
		if (c != cmd[j])
			return 0;
	}
}

/* Physical port digit that names a logical port, one character and a terminator */
uint8_t cmd_parse_port_separator(uint8_t idx)
{
	uint8_t d = cmd_buffer[idx] - '0';
	uint8_t c = cmd_buffer[idx + 1];
	uint8_t l;

	if (c != ' ' && c != 0)
		return 0;
	for (l = 0; l < 9; l++) {
		if (machine.log_to_phys_port[l] == d) {
			atoi_results_u8 = l;
			return 1;
		}
	}
	return 0;
}

/* ---------- test helpers ---------- */

static int tests_run, tests_failed;
#define CHECK(cond, msg) do {                                         \
	tests_run++;                                                  \
	if (!(cond)) { tests_failed++;                                \
		printf("  FAIL: %s  (%s:%d)\n", (msg), __FILE__, __LINE__); \
	} else { printf("  ok:   %s\n", (msg)); }                      \
} while (0)

static void run_cmd(const char *line)
{
	err_status = 0;
	set_cmd(line);
	qos_parse();
}

static uint32_t reg(uint16_t a)
{
	return hw_reg_get(a);
}

/* ---------- tests ---------- */

static void test_nothing_written_before_command(void)
{
	unsigned long w0;

	hw_reset();
	w0 = hw_writes;
	qos_show();
	send_qos();
	run_cmd("qos");
	CHECK(hw_writes == w0, "show and /qos.json never write a register");
	CHECK(err_status == 0, "bare qos is the show form, not an error");
}


static void test_port_pri_packing(void)
{
	int ok = 1, writes_ok = 1;

	for (unsigned p = 3; p <= 8; p++) {
		uint8_t v = p & 7;
		uint32_t exp_pp = (0xffffffffu & ~(7u << (3 * p))) | ((uint32_t)v << (3 * p));
		unsigned long w0;

		hw_reset();
		hw_reg_set(R_PORT_PRI, 0xffffffffu);
		hw_reg_set(R_PORT_PRI_DUP, 0);
		w0 = hw_writes;
		qos_port_pri_set(p, v);
		if (reg(R_PORT_PRI) != exp_pp || reg(R_PORT_PRI_DUP) != ((uint32_t)v << (3 * p)))
			ok = 0;
		if (hw_writes - w0 != 2)
			writes_ok = 0;
	}
	CHECK(ok, "PORT_PRI and PORT_PRI_DUP hold the 3-bit field at port*3 for ports 3-8, rest kept");
	CHECK(writes_ok, "each port priority write touches exactly the two registers");
}


static void test_dscp_class_map(void)
{
	static const uint8_t arg[8] = {0, 1, 2, 3, 4, 5, 6, 7};
	int ok = 1;

	memcpy(qos_arg, arg, sizeof(arg));
	hw_reset();
	for (unsigned r = 0; r < 7; r++)
		hw_reg_set(R_DSCP0 + 4 * r, 0xc0000000u);
	qos_map_set(QOS_MAP_DSCP);

	for (unsigned d = 0; d < 64; d++) {
		uint32_t v = (reg(R_DSCP0 + 4 * (d / 10)) >> ((d % 10) * 3)) & 7;
		if (v != (d >> 3))
			ok = 0;
	}
	CHECK(ok, "DSCP code point d holds class digit d>>3 (64 code points)");

	ok = 1;
	for (unsigned k = 0; k < 6; k++)
		if (((reg(0x518c) >> (3 * k)) & 7) != 6)
			ok = 0;
	CHECK(((reg(0x5188) >> 24) & 7) == 6 && ((reg(0x5188) >> 27) & 7) == 6 && ok,
	      "class 6 = code points 48-55: 48-49 top fields of 0x5188, 50-55 low fields of 0x518c");
	CHECK(((reg(0x518c) >> 18) & 7) == 7, "neighbouring code point 56 (class 7) untouched by class 6");

	ok = 1;
	for (unsigned r = 0; r < 7; r++)
		if ((reg(R_DSCP0 + 4 * r) >> 30) != 3)
			ok = 0;
	CHECK(ok, "bits 31:30 of every DSCP register are kept");
	CHECK((reg(0x5190) & 0x3ffff000u) == 0,
	      "last DSCP register: fields for code points 64-69 (not in use) are left as they were");
}


static void test_1p_map(void)
{
	static const uint8_t arg[8] = {7, 6, 5, 4, 3, 2, 1, 0};
	uint32_t exp = 0;

	memcpy(qos_arg, arg, sizeof(arg));
	hw_reset();
	hw_reg_set(R_1P, 0x88888888u);
	qos_map_set(QOS_MAP_1P);
	for (unsigned i = 0; i < 8; i++)
		exp |= (uint32_t)(8 | arg[i]) << (4 * i);
	CHECK(reg(R_1P) == exp, "802.1p map: 3-bit field at pcp*4, bit 3 of each nibble kept");
}


static void test_queue_map_machine_ports_only(void)
{
	static const uint8_t arg[8] = {0, 1, 2, 3, 4, 5, 6, 7};
	uint32_t exp = 0xffffffffu;
	int ok = 1;

	memcpy(qos_arg, arg, sizeof(arg));
	for (unsigned pri = 0; pri < 8; pri++)
		exp = (exp & ~(7u << (4 * pri))) | ((uint32_t)arg[pri] << (4 * pri));

	hw_reset();
	for (unsigned p = 0; p <= MACHINE_MAX_PORT + 1; p++)
		hw_reg_set(R_QID0 + 4 * p, 0xffffffffu);
	qos_map_set(QOS_MAP_QUEUE);

	for (unsigned p = MACHINE_MIN_PORT; p <= MACHINE_MAX_PORT; p++)
		if (reg(R_QID0 + 4 * p) != exp)
			ok = 0;
	CHECK(ok, "queue map written to every machine port");
	CHECK(reg(R_QID0 + 4 * (MACHINE_MAX_PORT + 1)) == 0xffffffffu,
	      "CPU port queue register not written");
}


static void test_trust_words(void)
{
	const uint32_t seed = 0xabcdef12u, keep = 0xfe000000u;
	unsigned long w0;
	int ok = 1;

	hw_reset();
	hw_reg_set(R_PRI_WEIGHT, seed);
	w0 = hw_writes;
	qos_trust_set(QOS_TRUST_PORT);
	ok = ok && reg(R_PRI_WEIGHT) == ((seed & keep) | 0x0811201u);
	CHECK(ok, "trust port: bits 24:0 = 0x0811201, bits 31:25 kept");

	qos_trust_set(QOS_TRUST_1P);
	CHECK(reg(R_PRI_WEIGHT) == ((seed & keep) | 0x0811030u),
	      "trust 1p: 0x0811030 (the saved word is not overwritten by later modes)");

	qos_trust_set(QOS_TRUST_DSCP);
	CHECK(reg(R_PRI_WEIGHT) == ((seed & keep) | 0x0814024u), "trust dscp: 0x0814024");

	qos_trust_set(QOS_TRUST_HW);
	CHECK(reg(R_PRI_WEIGHT) == seed, "trust hw restores the word from before the first trust command");
	CHECK(hw_writes - w0 == 4, "three trust writes and one restore, nothing else");
}


static void test_trust_hw_without_save_is_noop(void)
{
	unsigned long w0;

	hw_reset();
	hw_reg_set(R_PRI_WEIGHT, 0x12345678u);
	w0 = hw_writes;
	qos_trust_set(QOS_TRUST_HW);
	CHECK(reg(R_PRI_WEIGHT) == 0x12345678u && hw_writes == w0,
	      "trust hw before any trust command writes nothing");
}


static void test_json(void)
{
	const char *body;
	char want_head[256];
	unsigned long w0;
	int n = 0;

	hw_reset();
	hw_reg_set(R_PRI_WEIGHT, 0x00811201u);
	hw_reg_set(R_1P, 0x76543210u);
	for (unsigned p = 0; p <= MACHINE_MAX_PORT; p++)
		hw_reg_set(R_QID0 + 4 * p, 0x76543210u);
	w0 = hw_writes;
	slen = 0;
	send_qos();
	outbuf[slen] = 0;
	CHECK(hw_writes == w0, "/qos.json only reads");

	body = strstr((char *)outbuf, "\r\n\r\n");
	CHECK(body != NULL, "response has a header and a body");
	if (!body)
		return;
	body += 4;
	snprintf(want_head, sizeof(want_head),
		 "{\"w\":\"0x00811201\",\"sel\":\"0x00000000\",\"pp\":\"0x00000000\",\"p1\":\"0x76543210\","
		 "\"dscp\":[\"0x00000000\",\"0x00000000\",\"0x00000000\",\"0x00000000\","
		 "\"0x00000000\",\"0x00000000\",\"0x00000000\"],\"ports\":[");
	CHECK(strncmp(body, want_head, strlen(want_head)) == 0,
	      "JSON head: w, sel, pp, p1 and the seven DSCP words");
	snprintf(want_head, sizeof(want_head),
		 "{\"port\":5,\"log\":%d,\"q\":\"0x76543210\"},{\"port\":1,\"log\":%d,\"q\":\"0x76543210\"}",
		 MACHINE_MIN_PORT, MACHINE_MIN_PORT + 1);
	CHECK(strstr(body, want_head) != NULL,
	      "ports list: physical port number, logical index and the queue word");
	for (const char *s = body; (s = strstr(s, "\"port\":")) != NULL; s++)
		n++;
	CHECK(n == MACHINE_MAX_PORT - MACHINE_MIN_PORT + 1, "one entry per machine port");
	CHECK(strlen(body) >= 2 && strcmp(body + strlen(body) - 2, "]}") == 0, "JSON ends with ]}");
}


/* Every CLI case: a bad word changes no register, a good word changes the expected one */
static void test_parser(void)
{
	unsigned long w0;

	hw_reset();
	w0 = hw_writes;
	run_cmd("qos trust");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "qos trust without mode: error, no write");
	run_cmd("qos trust foo");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "qos trust foo: error, no write");
	run_cmd("qos 1p 0123456");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "7-digit 802.1p map: error, no write");
	run_cmd("qos 1p 01234568");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "digit 8 in a map: error, no write");
	run_cmd("qos dscp 0123456x");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "letter in a DSCP map: error, no write");
	run_cmd("qos queue 01234567 extra");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "extra word after a map: error, no write");
	run_cmd("qos pri 0 3");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "CPU/phys 0 is not a port: error, no write");
	run_cmd("qos pri 3 8");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "priority 8: error, no write");
	run_cmd("qos pri 12 3");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "two-digit port: error, no write");
	run_cmd("qos pri 3");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "qos pri without value: error, no write");
	run_cmd("qos frob");
	CHECK(err_status == ERR_INVALID_ARGUMENT && hw_writes == w0, "unknown keyword: error, no write");

	run_cmd("qos trust 1p");
	CHECK(err_status == 0 && (reg(R_PRI_WEIGHT) & 0x1ffffff) == 0x0811030,
	      "qos trust 1p: accepted, weight word written");

	run_cmd("qos pri 3 5");
	CHECK(err_status == 0 && ((reg(R_PORT_PRI) >> 9) & 7) == 5 && ((reg(R_PORT_PRI_DUP) >> 9) & 7) == 5,
	      "qos pri 3 5: physical port 3, both PORT_PRI registers updated");

	run_cmd("qos 1p 01234567");
	CHECK(err_status == 0 && reg(R_1P) == 0x76543210u, "qos 1p 01234567: accepted, PCP i -> i");

	run_cmd("qos dscp 76543210");
	CHECK(err_status == 0 && ((reg(0x5188) >> 24) & 7) == 1,
	      "qos dscp 76543210: class 6 takes the seventh digit (1), code point 48 holds it");
}


int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	printf("QoS host tests\n");
	test_nothing_written_before_command();
	test_port_pri_packing();
	test_dscp_class_map();
	test_1p_map();
	test_queue_map_machine_ports_only();
	/* first: the saved-word flag is module state that lives until the next boot */
	test_trust_hw_without_save_is_noop();
	test_trust_words();
	test_json();
	test_parser();
	printf("\n%d checks, %d failed\n", tests_run, tests_failed);
	return tests_failed ? 1 : 0;
}
