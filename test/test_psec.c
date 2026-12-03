/*
 * Host test of port security (rtl837x_l2x.c, psec_cli.c). The limit, count and
 * action registers and the L2 flush are the simulated register file of hw_mock.c.
 * cmd_parser.c is not built on the host, so the command words are tokenised
 * here and cmd_compare / atoi_short / cmd_parse_port_separator are small stand-ins
 * for the same-named functions in cmd_parser.c.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "machine.h"
#include "rtl837x_regs.h"
#include "rtl837x_l2x.h"
#include "hw_mock.h"

extern char out_buf[8192];
void out_reset(void);
extern uint8_t outbuf[TCP_OUTBUF_SIZE];
extern uint16_t slen;

/* ---------- command line stand-ins ---------- */

uint8_t cmd_words_len;
uint8_t cmd_words_b[15];
uint16_t atoi_results_short;
uint8_t atoi_results_u8;

/* Words are separated by single spaces; word n starts at cmd_words_b[n]. */
static void tokenise(const char *line)
{
	size_t n = strlen(line);

	memset(cmd_buffer, 0, CMD_BUF_SIZE);
	memcpy(cmd_buffer, line, n);
	cmd_words_len = 0;
	if (n == 0)
		return;
	cmd_words_b[cmd_words_len++] = 0;
	for (size_t i = 0; i + 1 < n && cmd_words_len < 15; i++)
		if (line[i] == ' ')
			cmd_words_b[cmd_words_len++] = (uint8_t)(i + 1);
}

uint8_t cmd_compare(uint8_t start, const uint8_t *cmd)
{
	uint8_t i, j = 0;

	if (start >= cmd_words_len)
		return 0;
	i = cmd_words_b[start];
	while (cmd[j] && cmd_buffer[i + j] == cmd[j])
		j++;
	return cmd[j] == 0 && (cmd_buffer[i + j] == ' ' || cmd_buffer[i + j] == 0);
}

/* Up to five digits, fails on overflow; the value is in atoi_results_short */
uint8_t atoi_short(uint8_t idx)
{
	uint8_t cnt = 0;

	atoi_results_short = 0;
	while (cmd_buffer[idx] >= '0' && cmd_buffer[idx] <= '9') {
		uint32_t v = (uint32_t)atoi_results_short * 10 + (cmd_buffer[idx] - '0');

		if (cnt >= 5 || v > 65535)
			return 0;
		atoi_results_short = (uint16_t)v;
		idx++;
		cnt++;
	}
	return cnt;
}

/* The test machine maps logical port i to physical port i + 1 (env_tables.c),
 * so physical 1-9 gives logical 0-8. The result is in atoi_results_u8. */
uint8_t cmd_parse_port_separator(uint8_t idx)
{
	uint8_t d = cmd_buffer[idx];

	if (d < '1' || d > '9')
		return 0;
	if (cmd_buffer[idx + 1] != ' ' && cmd_buffer[idx + 1] != 0)
		return 0;
	atoi_results_u8 = (uint8_t)(d - '1');
	return 1;
}

/* ---------- test helpers ---------- */

static int tests_run, tests_failed;
#define CHECK(cond, msg) do {                                         \
	tests_run++;                                                  \
	if (!(cond)) { tests_failed++;                                \
		printf("  FAIL: %s  (%s:%d)\n", (msg), __FILE__, __LINE__); \
	} else { printf("  ok:   %s\n", (msg)); }                      \
} while (0)

#define LIMIT_REG(p)	(RTL837X_L2_LRN_PORT_CONSTRAINT + ((p) << 2))
#define COUNT_REG(p)	(RTL837X_L2_LRN_PORT_CONSTRT_CNT + ((p) << 2))

/* Boot state as port_l2_setup() leaves it (rtl837x_port.c:462-474): every
 * limit at 0x1040, action bit 0 set, no learned entries, age 300 s. */
static void boot_state(void)
{
	hw_reset();
	for (unsigned p = 0; p < 9; p++) {
		hw_reg_set(LIMIT_REG(p), PSEC_LIMIT_OFF);
		hw_reg_set(COUNT_REG(p), 0);
	}
	hw_reg_set(RTL837X_L2_LRN_PORT_CONSTRT_ACT, 1);
	hw_reg_set(RTL837X_L2_AGE_CTRL, 300 * L2X_AGE_RAW_PER_S);
	psec_on = 0;
	psec_full = 0;
	err_status = 0;
	out_reset();
}

/* Run one command line the way cmd_parser() would hand it over */
static void run(const char *line)
{
	tokenise(line);
	psec_parse();
}

static unsigned count_in_out(const char *needle)
{
	unsigned n = 0;
	const char *p = out_buf;
	size_t len = strlen(needle);

	while ((p = strstr(p, needle)) != NULL) {
		n++;
		p += len;
	}
	return n;
}

static void json_out(void)
{
	slen = 0;
	send_l2cfg();
	outbuf[slen] = 0;
}

/* The JSON body: the HTTP header that html_out.c puts in front ends with a blank line */
static char *json_body(void)
{
	return strstr((char *)outbuf, "\r\n\r\n") + 4;
}

/* ---------- tests ---------- */

static void test_default_off(void)
{
	printf("default off\n");
	boot_state();
	unsigned long w0 = hw_writes, r0 = hw_reads;

	CHECK(psec_on == 0 && psec_full == 0, "no port limit is set at boot");
	if (psec_on)
		psec_tick();	/* the caller's gate: nothing runs while psec_on is 0 */
	CHECK(hw_writes == w0 && hw_reads == r0, "no register access while the feature is off");
	json_out();
	CHECK(hw_writes == w0, "the JSON sender writes nothing");
	CHECK(strstr(json_body(), "\"psec\":{\"act\":1,\"ports\":[{\"port\":1,\"limit\":4160,\"count\":0,\"full\":false}") != NULL,
	      "JSON reports the boot limit as 4160 (off) on every port");
}

static void test_set_and_off(void)
{
	printf("psec <port> <n>, psec <port> off\n");
	boot_state();

	run("psec 3 8");
	CHECK(err_status == 0, "psec 3 8 is accepted");
	CHECK(hw_reg_get(LIMIT_REG(2)) == 8, "physical 3 (logical 2) writes limit 8 at 0x5384+4*2");
	CHECK(hw_reg_get(LIMIT_REG(0)) == PSEC_LIMIT_OFF, "other ports keep the boot value");
	CHECK(psec_on == PORT_BIT(2), "only logical 2 is marked as limited");

	run("psec 8 8");
	CHECK(hw_reg_get(LIMIT_REG(7)) == 8, "physical 8 (logical 7) writes limit 8 at 0x5384+4*7");

	run("psec 3 off");
	CHECK(err_status == 0, "psec 3 off is accepted");
	CHECK(hw_reg_get(LIMIT_REG(2)) == PSEC_LIMIT_OFF, "off writes the boot value 0x1040");
	CHECK((psec_on & PORT_BIT(2)) == 0, "off clears the port's limit flag");
	CHECK((psec_on & PORT_BIT(7)) != 0, "a limit on another port is kept");
}

static void test_flush_on_change(void)
{
	printf("changing a limit flushes that port only\n");
	boot_state();
	uint8_t a[6] = { 0x02, 0, 0, 0, 0, 0x01 }, b[6] = { 0x02, 0, 0, 0, 0, 0x02 };

	hw_l2_put(10, a, 1, 2, false);
	hw_l2_put(11, b, 1, 4, false);
	CHECK(hw_l2_find(a, 1) != NULL && hw_l2_find(b, 1) != NULL, "two learned entries exist");

	run("psec 3 8");
	CHECK(hw_l2_find(a, 1) == NULL, "the entry on the changed port is flushed");
	CHECK(hw_l2_find(b, 1) != NULL, "the entry on another port is kept");
}

static void test_bad_input_writes_nothing(void)
{
	printf("invalid commands write nothing\n");
	static const char *bad[] = {
		"psec 3 0", "psec 3 4097", "psec 3 65536", "psec 3 8x", "psec 3 x", "psec 3 -1",
		"psec 0 8", "psec 12 8", "psec 3", "psec 3 8 9", "psec 3 off 1",
		"psec action drop", "psec 3 0x10",
	};
	boot_state();
	run("psec 3 4");		/* a valid state first, so "unchanged" means something */
	err_status = 0;
	unsigned long w0 = hw_writes;
	uint32_t lim = hw_reg_get(LIMIT_REG(2));
	uint8_t a[6] = { 0x02, 0, 0, 0, 0, 0x09 };
	hw_l2_put(20, a, 1, 2, false);

	int all_rejected = 1, untouched = 1;
	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		err_status = 0;
		run(bad[i]);
		if (err_status != ERR_INVALID_ARGUMENT)
			all_rejected = 0;
		if (hw_writes != w0 || hw_reg_get(LIMIT_REG(2)) != lim || psec_on != PORT_BIT(2)
		    || hw_l2_find(a, 1) == NULL)
			untouched = 0;
	}
	CHECK(all_rejected, "every invalid line sets ERR_INVALID_ARGUMENT");
	CHECK(untouched, "no register write and no flush for any invalid line");
}

static void test_tick_logs_per_transition(void)
{
	printf("psec_tick logs once per transition\n");
	boot_state();
	run("psec 3 2");
	out_reset();

	hw_reg_set(COUNT_REG(2), 2);
	psec_tick();
	CHECK(count_in_out("PSEC: port 3 reached its limit of 2 addresses\n") == 1, "reaching the limit logs once");
	psec_tick();
	CHECK(count_in_out("PSEC: port 3") == 1, "staying at the limit does not log again");

	hw_reg_set(COUNT_REG(2), 1);
	psec_tick();
	CHECK((psec_full & PORT_BIT(2)) == 0, "falling below the limit re-arms the port");
	CHECK(count_in_out("PSEC: port 3") == 1, "falling below the limit does not log");

	hw_reg_set(COUNT_REG(2), 2);
	psec_tick();
	CHECK(count_in_out("PSEC: port 3") == 2, "a new transition to the limit logs again");

	run("psec 3 8");
	CHECK((psec_full & PORT_BIT(2)) == 0, "changing the limit clears the full state");
}

static void test_json(void)
{
	printf("/l2cfg.json\n");
	boot_state();
	run("psec 3 8");
	hw_reg_set(COUNT_REG(2), 3);
	json_out();
	const char *age = "{\"age\":300,\"ageraw\":\"0x000005dc\",";
	CHECK(strncmp(json_body(), age, strlen(age)) == 0, "the age part is unchanged");
	CHECK(strstr(json_body(), "\"psec\":{\"act\":1,\"ports\":[") != NULL, "psec object with the action");
	CHECK(strstr(json_body(), "{\"port\":3,\"limit\":8,\"count\":3,\"full\":false}") != NULL,
	      "physical port 3 shows limit, count and full");
	size_t n = strlen(json_body());
	CHECK(n >= 3 && strcmp(json_body() + n - 3, "]}}") == 0, "JSON closes the port list, psec and the root");
}

static void test_action_rmw(void)
{
	printf("action register read-modify-write\n");
	boot_state();
	hw_reg_set(RTL837X_L2_LRN_PORT_CONSTRT_ACT, 0x12345677);
	psec_action_set(2);
	CHECK(hw_reg_get(RTL837X_L2_LRN_PORT_CONSTRT_ACT) == 0x12345676, "bits 1:0 set to 2, bits 31:2 kept");
	psec_action_set(0);
	CHECK(hw_reg_get(RTL837X_L2_LRN_PORT_CONSTRT_ACT) == 0x12345674, "bits 1:0 cleared, bits 31:2 kept");
}

static void test_show(void)
{
	printf("psec with no argument\n");
	boot_state();
	run("psec 3 8");
	hw_reg_set(COUNT_REG(2), 8);
	psec_tick();
	out_reset();
	run("psec");
	CHECK(count_in_out("port 3 limit 8, learned 8 (limit reached)\n") == 1, "table shows the limit and the count");
	CHECK(count_in_out("port 1 limit off, learned 0\n") == 1, "table shows off for ports without a limit");
}

int main(void)
{
	test_default_off();
	test_set_and_off();
	test_flush_on_change();
	test_bad_input_writes_nothing();
	test_tick_logs_per_transition();
	test_json();
	test_action_rmw();
	test_show();
	printf("%d checks, %d failed\n", tests_run, tests_failed);
	return tests_failed ? 1 : 0;
}
