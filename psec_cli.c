/*
 * Command line interface of the port security (MAC limit per port) for the RTL837x platform
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "machine.h"
#include "rtl837x_l2x.h"

#pragma codeseg BANK2
#pragma constseg BANK2

extern __xdata uint8_t cmd_buffer[CMD_BUF_SIZE];
extern __xdata uint8_t cmd_words_len;
extern __xdata uint8_t cmd_words_b[15];
extern __xdata uint16_t atoi_results_short;
extern __xdata uint8_t atoi_results_u8;
uint8_t cmd_compare(uint8_t start, __code const uint8_t * cmd);
uint8_t atoi_short(uint8_t idx);
uint8_t cmd_parse_port_separator(uint8_t idx);

#define PSEC_USAGE	"psec [<port> <1-4096>|<port> off]\n"


static void psec_err(__code const char * __xdata msg)
{
	err_status = ERR_INVALID_ARGUMENT;
	print_string("Error: ");
	print_string(msg);
}


/* A decimal argument that fills its word (followed by SPACE or NUL).
 * Returns 0 when not a number; the value is in atoi_results_short. */
static uint8_t psec_number(__xdata uint8_t idx)
{
	uint8_t n = atoi_short(idx);

	if (!n)
		return 0;
	if (cmd_buffer[idx + n] != ' ' && cmd_buffer[idx + n] != NUL)
		return 0;
	return 1;
}


/* psec <port> <1-4096>|off. Everything is validated before the port is touched.
 * Port digits are physical; cmd_parse_port_separator() gives the logical port. */
static void psec_cli_limit(void)
{
	static __xdata uint16_t limit;
	static __xdata uint8_t port;

	if (cmd_words_len != 3 || !cmd_parse_port_separator(cmd_words_b[1]) ||
	    !MACHINE_PORT_VALID(atoi_results_u8)) {
		psec_err(PSEC_USAGE);
		return;
	}
	port = atoi_results_u8;
	if (cmd_compare(2, "off")) {
		limit = PSEC_LIMIT_OFF;
	} else if (psec_number(cmd_words_b[2]) && atoi_results_short >= 1 &&
		   atoi_results_short <= PSEC_LIMIT_MAX) {
		limit = atoi_results_short;
	} else {
		psec_err(PSEC_USAGE);
		return;
	}
	psec_limit_set(port, limit);
}


void psec_parse(void) __banked __reentrant
{
	if (cmd_words_len < 2) {
		psec_show();
		return;
	}
	psec_cli_limit();
}
