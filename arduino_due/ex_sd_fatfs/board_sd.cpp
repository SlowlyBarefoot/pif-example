// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file board_sd.cpp
 * @brief The SD card of the board on SPI0, behind a PifSd.
 *
 * Drives SPI0 through the Arduino SPI library and hands the bytes to pif_sd_spi, which does the card protocol
 * in its SPI mode. Nothing but an SPI port and one free pin for the chip select is needed, and every line is
 * on a header, so this works on a Due as it comes.
 *
 * Everything above this file works on the PifSd that boardSdGetCard() gives and never learns which bus it is
 * on, so the same app_main.cpp runs over the other bus module, pif_sd_sdio, where a board has the pins for it.
 * The Nucleo-F411RE example does that (pif-example/nucleo_f411re/ex_sd); a stock Due cannot, because one of
 * the six HSMCI lines, MCDA0, is wired only to the TX LED and comes out on no header.
 *
 * This holds the CPU while the card works, which is what the pifSd_ functions say they do.
 */
#include "ex_sd_fatfs.h"
#include "app_port.h"
#include "board_sd.h"

#include "storage/pif_sd_spi.h"

#include <SPI.h>


/// Chip select of the card. D9 (PC21) is a plain digital pin with no SPI role of its own, so it cannot be
/// confused with one of the hardware chip selects the SPI library drives (D4, D10, D52 and pin 78).
#define SD_SPI_CS_PIN			9

/// The SPI clock of the Due is MCK / divider with MCK at 84MHz. 210 gives 400kHz, which is the fastest a card
/// takes until it has been identified; 4 gives 21MHz, the fastest step at or below the 25MHz a card takes in
/// its default speed mode.
#define SD_SPI_DIV_SLOW			210
#define SD_SPI_DIV_FAST			4


static PifSdSpi s_sd;
static BOOL s_ready;


static void _actSelect(PifSdSpi *p_owner, BOOL select)
{
	(void)p_owner;

	digitalWrite(SD_SPI_CS_PIN, select ? LOW : HIGH);
}

static void _actTransfer(PifSdSpi *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	size_t i;
	uint8_t in;

	(void)p_owner;

	// A card that is only being clocked, to let it finish something or to wake it, is sent 0xFF.
	for (i = 0; i < size; i++) {
		in = SPI.transfer(p_write ? p_write[i] : 0xFF);
		if (p_read) p_read[i] = in;
	}
}

static void _actSetClock(PifSdSpi *p_owner, BOOL fast)
{
	(void)p_owner;

	SPI.setClockDivider(fast ? SD_SPI_DIV_FAST : SD_SPI_DIV_SLOW);
}

PifSd *boardSdGetCard(void)
{
	if (!s_ready) {
		pinMode(SD_SPI_CS_PIN, OUTPUT);
		digitalWrite(SD_SPI_CS_PIN, HIGH);
		SPI.begin();
		SPI.setBitOrder(MSBFIRST);
		SPI.setDataMode(SPI_MODE0);
		SPI.setClockDivider(SD_SPI_DIV_SLOW);
		s_ready = pifSdSpi_Init(&s_sd, PIF_ID_AUTO, _actSelect, _actTransfer, _actSetClock);
		if (!s_ready) return NULL;
	}
	return &s_sd.parent;
}
