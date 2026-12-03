#include <stdint.h>
#include "rtl837x_common.h"
#include "page_impl.h"

extern __xdata uint8_t outbuf[TCP_OUTBUF_SIZE];
extern __xdata uint16_t slen;

__code const uint8_t * __code const HTTP_RESPONSE_JSON = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\n\r\n";
__code const uint8_t * __code const HTTP_RESPONSE_TXT = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/plain\r\n\r\n";

void bool_to_json(char c)
{
	str_code_to_html(c ? "true" : "false");
}

//  Convert uint8_t to ascii HEX char.
void byte_to_html(uint8_t val)
{
	/* Written inline: a call per digit would keep val alive across calls,
	 * and SDCC then spills it to internal RAM, which costs stack. */
	outbuf[slen++] = itohex(val >> 4);
	outbuf[slen++] = itohex(val);
}

void char_to_html(char c)
{
	outbuf[slen++] = c;
}

/* Converts a uint8_t to raw string.
   Suppress leading zeros.
*/
void itoa_html(uint8_t v)
{
	uint8_t t = (v / 100);
	// when print_zeros is not zero, we know that a non-zero number has printed.
	// That have to print all the next numbers.
	uint8_t print_zeros = t;
	if (print_zeros)
		outbuf[slen++] = '0' + t;
	t = (v / 10) % 10;
	print_zeros |= t;
	if (print_zeros)
		outbuf[slen++] = '0' + t;
	outbuf[slen++] = '0' + (v % 10);
}

/* In common code, so that the BANK4 JSON senders can use it too. */
void itoa16_html(uint16_t v) /* up to five digits (65535) */
{
	/* Digits by repeated subtraction (no 16-bit / or %, see itoa_short). */
	uint8_t print_zeros = 0;
	uint8_t d = 0;

	while (v >= 10000u) { v -= 10000u; d++; }
	if (d) { char_to_html('0' + d); print_zeros = 1; }
	d = 0;
	while (v >= 1000u) { v -= 1000u; d++; }
	if (d || print_zeros) { char_to_html('0' + d); print_zeros = 1; }
	d = 0;
	while (v >= 100u) { v -= 100u; d++; }
	if (d || print_zeros) { char_to_html('0' + d); print_zeros = 1; }
	d = 0;
	while (v >= 10u) { v -= 10u; d++; }
	if (d || print_zeros) char_to_html('0' + d);
	char_to_html('0' + v);
}

void str_code_to_html(__code const char *s)
{
	/* Same bytes as one char_to_html() per character; slen is stored once. */
	__xdata uint16_t n = slen;

	while (*s)
		outbuf[n++] = *s++;
	slen = n;
}

void json_add_array_string_item(__code const char *item) {
	if (slen > 0 && outbuf[slen - 1] != '[')
		char_to_html(',');
	str_code_to_html(item);
}

void json_add_array_uint_item(uint8_t x) {
	 if (slen > 0 && outbuf[slen - 1] != '[')
        char_to_html(',');
    itoa_html(x);
}
