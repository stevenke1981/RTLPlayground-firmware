#pragma codeseg BANK3
#pragma constseg BANK3

#include <8051.h>
#include <stdint.h>
#include <stdbool.h>

#include "rtl837x_sfr.h"
#include "rtl837x_regs.h"
#include "rtl837x_common.h"
#include "rtl837x_pins.h"
#include "rtl837x_phy.h"
#include "rtl837x_port.h"
#include "rtl837x_serdes.h"
#include "machine.h"
#include "phy.h"
#include "boot.h"
#include "sfp.h"
#include "timer.h"

extern __code const struct machine machine;

// SFP1 b0 = 1 => module missing, b1 = 1 => LOS;
// SFP2 b4 = 1 => module missing, b5 = 1 => LOS;

__xdata uint8_t sfp_pins_last;
__xdata char sfp_module_vendor[2][17];
__xdata char sfp_module_model[2][17];
__xdata char sfp_module_serial[2][17];
__xdata uint8_t sfp_options[2];
__xdata uint8_t sfp_buf[16];	/* scratch for one I2C transaction, the controller reads at most 16 bytes */
__xdata uint8_t sfp_speed[2];
__xdata uint8_t sfp_quirks[2];
__xdata struct timer sfp_wake[2];
__xdata uint8_t sfp_wake_pending[2];
__xdata uint8_t sfp_enhanced[2];	/* A0h byte 93, SFF-8472 enhanced options */
__xdata uint8_t sfp_ddm_flags[2][4];	/* last A2h 112, 113 (alarm), 116, 117 (warning) */
__xdata struct timer sfp_ddm_poll;

/*
 * SFF-8472 alarm and warning flags: A2h bytes 112-113 and 116-117, read through
 * the 0x51 device as registers 240-245. Bit 7 of byte 112 down to bit 6 of
 * byte 113 are temperature, Vcc, TX bias, TX power and RX power, each high then
 * low; the remaining bits of byte 113 are optional and ignored. The module sets
 * them against its own thresholds, so no calibration is needed here.
 */
#define SFP_DDM_FLAGS_REG	240
#define SFP_DDM_FLAGS_LEN	6
#define SFP_DDM_LO_MASK		0xc0
#define SFP_DDM_POLL_TICKS	(5 * CLOCK_SECOND)
#define SFP_DIAG_DDM		0x40	/* A0h byte 92: digital diagnostics implemented */
#define SFP_ENH_FLAGS		0x80	/* A0h byte 93: alarm/warning flags implemented */

/* In flag bit order: byte 112 bit 7 first, byte 113 bit 6 last */
static __code const char sfp_ddm_names[10][8] = {
	"TEMP-HI", "TEMP-LO", "VCC-HI", "VCC-LO", "BIAS-HI",
	"BIAS-LO", "TX-HI", "TX-LO", "RX-HI", "RX-LO",
};


__code enum sfp_quirk {
	SFP_QUIRK_DDM = (1 << 0),
};

struct sfp_quirk_entry {
	__code const char *vendor; // Set vendor or model to 0 to act as wildcard
	__code const char *model;
	uint8_t quirks;
};

static __code const struct sfp_quirk_entry sfp_quirk_table[] = {
	{ "QSFPTEK", "QT-SFP+-T", SFP_QUIRK_DDM },
};




static inline uint8_t sfp_rate_to_sds_config(uint8_t rate)
{
	if (rate == 0x1 || rate == 0x2)
		return SDS_100FX;
	if (rate == 0xc || rate == 0xd)
		return SDS_1000BASEX;
	if (rate >= 0x19 && rate <= 0x20)  // Ethernet 2.5 GBit
		return SDS_2500BASEX;
	if (rate >= 0x62 /* && rate < 0x70 */) // Force higher rates to 10G (e.g., 25G, 50G)
		return SDS_10GBASER;

	return 0xff;
}




bool sfp_print_info(uint8_t sfp) __banked
{
	// This loops over the Vendor-name, Vendor OUI, Vendor PN and Vendor rev ASCII fields
	for (uint8_t i = 16; i < 64; i++) {
		if (!(i & 0xf) && !sfp_read_block(sfp, i, 16))
			return false;
		if (i < 20 || i >= 60 || (i >= 36 && i < 40)) // Skip Non-ASCII codes
			continue;
		uint8_t c = sfp_buf[i & 0xf];
		if (c)
			write_char(c);
	}
	print_string("\n");

	return true;
}


// Normalize strings from EEPROM by removing any trailing spaces; this allows simpler comparisons
bool sfp_read_field(__xdata char *dst, uint8_t sfp, uint8_t start, uint8_t length) __banked __reentrant
{
	if (!sfp_read_block(sfp, start, length))
		return false;

	dst[length] = NUL;
	for (uint8_t i = 0; i < length; i++) {
		uint8_t c = sfp_buf[i];
		if (c && (c < 0x20 || c > 0x7e || c == '"' || c == '\\'))
			c = '.';
		dst[i] = c;
	}

	while (length-- > 0 && (dst[length] == ' ' || dst[length] == NUL))
		dst[length] = NUL;

	return true;
}



bool sfp_get_info(uint8_t sfp) __banked
{
	if (!sfp_read_field(sfp_module_vendor[sfp], sfp, 20, 16))
		return false;
	if (!sfp_read_field(sfp_module_model[sfp], sfp, 40, 16))
		return false;

	return sfp_read_field(sfp_module_serial[sfp], sfp, 68, 16);
}



void sfp_apply_quirks(uint8_t sfp) __banked __reentrant
{
	sfp_quirks[sfp] = 0;

	for (uint8_t i = 0; i < sizeof(sfp_quirk_table) / sizeof(*sfp_quirk_table); i++) {
		if (!sfp_quirk_table[i].vendor || !strcmp(sfp_module_vendor[sfp], sfp_quirk_table[i].vendor)) {
			if (!sfp_quirk_table[i].model || !strcmp(sfp_module_model[sfp], sfp_quirk_table[i].model)) {
				sfp_quirks[sfp] |= sfp_quirk_table[i].quirks;
			}
		}
	}

	if (sfp_quirks[sfp] & SFP_QUIRK_DDM) {
		if (!(sfp_options[sfp] & 0x40)) {
			// The module reports that DDM is not implemented, but try a dummy read to confirm
			// 0xff would mean a failed I2C read or an impossible (per spec) voltage greater than 6.5V
			if (sfp_read_block(sfp, 226, 1) && sfp_buf[0] != 0xff) {
				sfp_options[sfp] |= 0x40;
			}
		}
	}
}


/* Inititalize SFP GPIOs */
void setup_sfp_gpio(void) __banked
{
	for (uint8_t sfp = 0; sfp < 2; sfp++) {
		if (machine.sds_settings[sfp].usage != SDS_SFP)
			continue;
		gpio_input_setup(machine.sds_settings[sfp].sds_settings_t.sfp.pin_detect);
		gpio_input_setup(machine.sds_settings[sfp].sds_settings_t.sfp.pin_los);
		gpio_output_setup(machine.sds_settings[sfp].sds_settings_t.sfp.pin_tx_disable, 0);
	}
}



static bool sfp_module_read(uint8_t sfp)
{
	uint8_t rate;

	// Read Reg 11: Encoding, see SFF-8472 and SFF-8024
	// Read Reg 12: Signalling rate (including overhead) in 100Mbit: 0xd: 1Gbit, 0x67:10Gbit
	if (!sfp_read_block(sfp, 11, 2))
		return false;

	rate = sfp_buf[1];
	if (sfp_speed[sfp] == SFP_SPEED_100M)
		rate = 0x1;
	else if (sfp_speed[sfp] == SFP_SPEED_1G)
		rate = 0xc;
	else if (sfp_speed[sfp] == SFP_SPEED_2G5)
		rate = 0x19;
	else if (sfp_speed[sfp] == SFP_SPEED_10G)
		rate = 0x69;
	print_string("  Rate: "); print_byte(rate);  // Normally 1, but 0 for DAC, can be ignored?
	print_string("  Encoding: "); print_byte(sfp_buf[0]);
	print_string("  Module: ");
	if (!sfp_print_info(sfp))
		return false;
	print_string("\n");

	if (!sfp_read_block(sfp, 92, 2))
		return false;
	sfp_options[sfp] = sfp_buf[0];
	sfp_enhanced[sfp] = sfp_buf[1];
	// A module already out of range when inserted is reported on the first poll
	sfp_ddm_flags[sfp][0] = sfp_ddm_flags[sfp][1] = sfp_ddm_flags[sfp][2] = sfp_ddm_flags[sfp][3] = 0;
	if (!sfp_get_info(sfp))
		return false;

	sfp_apply_quirks(sfp);
	sds_pcs_config(sfp, sfp_rate_to_sds_config(rate), true);

	return true;
}


static void sfp_print_ddm_flags(uint8_t hi, uint8_t lo)
{
	uint8_t i;
	bool any = false;

	for (i = 0; i < 10; i++) {
		if (((i < 8) ? hi : lo) & (0x80 >> (i & 7))) {
			write_char(' ');
			print_string(sfp_ddm_names[i]);
			any = true;
		}
	}
	if (!any)
		print_string(" none");
}

/* Log a change in the module's alarm or warning flags; syslog gets the line too */
static void sfp_poll_ddm_flags(uint8_t sfp, uint8_t port)
{
	__xdata uint8_t *last = sfp_ddm_flags[sfp];

	if (!(sfp_options[sfp] & SFP_DIAG_DDM) || !(sfp_enhanced[sfp] & SFP_ENH_FLAGS))
		return;
	if (!sfp_read_block(sfp, SFP_DDM_FLAGS_REG, SFP_DDM_FLAGS_LEN))
		return;
	sfp_buf[1] &= SFP_DDM_LO_MASK;
	sfp_buf[5] &= SFP_DDM_LO_MASK;
	if (last[0] == sfp_buf[0] && last[1] == sfp_buf[1] && last[2] == sfp_buf[4] && last[3] == sfp_buf[5])
		return;
	last[0] = sfp_buf[0];
	last[1] = sfp_buf[1];
	last[2] = sfp_buf[4];
	last[3] = sfp_buf[5];

	print_string("\n<SFP-DDM>  port: "); print_phys_port(port);
	print_string("  alarm:"); sfp_print_ddm_flags(last[0], last[1]);
	print_string("  warning:"); sfp_print_ddm_flags(last[2], last[3]);
	write_char('\n');
}


void handle_sfp(void) __banked
{
	__xdata bool poll_ddm = timer_expired(&sfp_ddm_poll);

	if (poll_ddm)
		timer_set(&sfp_ddm_poll, SFP_DDM_POLL_TICKS);

	for (__xdata uint8_t sds = 0; sds < 2; sds++) {
		if (machine.sds_settings[sds].usage != SDS_SFP)
			continue;

		__xdata uint8_t port = sds == 1 ? MAC_SDS1 : MAC_SDS0;

		if (!gpio_pin_test(machine.sds_settings[sds].sds_settings_t.sfp.pin_detect)) {
			if (sfp_pins_last & (0x1 << (sds << 2))) {
				sfp_pins_last &= ~(0x01 << (sds << 2));
				print_string("\n<MODULE INSERTED>  port: "); print_phys_port(port); write_char('\n');
				timer_set(&sfp_wake[sds], SFP_WAKE_TICKS);
				sfp_wake_pending[sds] = 1;
			} else if (sfp_wake_pending[sds] && timer_expired(&sfp_wake[sds])) {
				sfp_wake_pending[sds] = 0;
				if (!sfp_module_read(sds)) {
					print_string("SFP: an I2C read failed, retrying on the next poll\n");
					sfp_pins_last |= 0x01 << (sds << 2);
				}
			} else if (poll_ddm && !sfp_wake_pending[sds]) {
				sfp_poll_ddm_flags(sds, port);
			}
		} else {
			if (!(sfp_pins_last & (0x1 << (sds << 2)))) {
				sfp_pins_last |= 0x01 << (sds << 2);
				sfp_wake_pending[sds] = 0;
				sfp_enhanced[sds] = 0;
				print_string("\n<MODULE REMOVED>  port: "); print_phys_port(port); write_char('\n');
				sds_pcs_config(sds, SDS_OFF, false);
			}
		}

		if (machine.sds_settings[sds].sds_settings_t.sfp.pin_los == GPIO_NA)
			continue;
		if (!gpio_pin_test(machine.sds_settings[sds].sds_settings_t.sfp.pin_los)) {
			if (sfp_pins_last & (0x2 << (sds << 2))) { // 0x2 0x08
				sfp_pins_last &= ~(0x02 << (sds << 2));
				print_string("\n<SFP-RX OK>  port: "); print_phys_port(port); write_char('\n');
			}
		} else {
			if (!(sfp_pins_last & 0x2 << (sds << 2))) {
				sfp_pins_last |= 0x02 << (sds << 2);
				print_string("\n<SFP-RX LOS>  port: "); print_phys_port(port); write_char('\n');
			}
		}
	}
}
