/*
 * Command line interface of the loop detection for the RTL837x platform
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "rtl837x_loop.h"

#pragma codeseg BANK2
#pragma constseg BANK2

extern __xdata uint8_t cmd_buffer[CMD_BUF_SIZE];
extern __xdata uint8_t cmd_words_len;
extern __xdata uint8_t cmd_words_b[15];
extern __xdata uint16_t atoi_results_short;
uint8_t cmd_compare(uint8_t start, __code const uint8_t * cmd);
uint8_t atoi_short(uint8_t idx);


static void loop_err(__code const char *msg) __reentrant
{
	err_status = ERR_INVALID_ARGUMENT;
	print_string("Error: ");
	print_string(msg);
}


/* A decimal argument that fills its word (followed by SPACE or NUL).
 * Returns 0 when not a number; the value is in atoi_results_short. */
static uint8_t loop_number(__xdata uint8_t idx)
{
	uint8_t n = atoi_short(idx);

	if (!n)
		return 0;
	if (cmd_buffer[idx + n] != ' ' && cmd_buffer[idx + n] != NUL)
		return 0;
	return 1;
}


static uint8_t loop_cli_recover(void) __reentrant
{
	uint16_t v;

	if (!loop_number(cmd_words_b[2]))
		return 0;
	v = atoi_results_short;
	if (v && (v < LOOP_RECOVER_MIN_S || v > LOOP_RECOVER_MAX_S))
		return 0;
	loop_recover_set(v);
	return 1;
}


void loop_parse(void) __banked __reentrant
{
	if (cmd_words_len < 2) {
		loop_show();
		return;
	}
	if (cmd_words_len == 2) {
		if (cmd_compare(1, "on")) {
			loop_enable();
			return;
		}
		if (cmd_compare(1, "off")) {
			loop_disable();
			return;
		}
		if (cmd_compare(1, "clear")) {
			loop_release_all();
			return;
		}
		goto err;
	}
	if (cmd_words_len != 3)
		goto err;
	if (cmd_compare(1, "interval")) {
		if (!loop_number(cmd_words_b[2]) || !atoi_results_short || atoi_results_short > LOOP_INTERVAL_MAX_S)
			goto err;
		loop_interval = atoi_results_short;
		return;
	}
	if (cmd_compare(1, "recover")) {
		if (!loop_cli_recover())
			goto err;
		return;
	}
err:
	loop_err("loopdet [on|off|interval <1-60>|recover <0|10-3600>|clear]\n");
}
