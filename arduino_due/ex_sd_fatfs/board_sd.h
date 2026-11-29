// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file board_sd.h
 * @brief The SD card of the board, on the one bus an Arduino Due can reach it by.
 *
 * Everything above this file works on the PifSd that boardSdGetCard() gives and never learns which bus it is
 * on. On a Due that bus is SPI; the Nucleo-F411RE example (pif-example/nucleo_f411re/ex_sd) puts the same
 * application over pif_sd_sdio instead, with nothing changed above this line.
 */
#ifndef BOARD_SD_H
#define BOARD_SD_H


#include "storage/pif_sd.h"


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets the bus up the first time it is called and gives the card. The card is not started yet: the
 *        application calls pifSd_Start() on it, after a card change as well.
 * @return The card, or NULL when the bus could not be set up at all.
 */
PifSd *boardSdGetCard(void);

#ifdef __cplusplus
}
#endif


#endif	// BOARD_SD_H
