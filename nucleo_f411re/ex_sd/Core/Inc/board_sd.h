/**
 * @file board_sd.h
 * @brief The SD card of the board, on either of the two buses a Nucleo-F411RE can reach it by.
 *
 * SD_BUS picks the bus. Everything above this file works on the PifSd that boardSdGetCard() gives and never
 * learns which one it is, which is the point of the example: app_main.c is the same file either way.
 */
#ifndef BOARD_SD_H
#define BOARD_SD_H


#include "storage/pif_sd.h"


#define SD_BUS_SPI			0	/**< SPI2, as ex_sd.ioc has it: SCK PB10, MISO PC2, MOSI PC3. pif_sd_spi */
#define SD_BUS_SDIO			1	/**< The SDIO peripheral of the STM32F411, pif_sd_sdio */

/** Change this line, or hand -DSD_BUS=SD_BUS_SDIO to the compiler. Both work on a Nucleo-F411RE as it comes;
 *  see the README for which pins each one takes. */
#ifndef SD_BUS
#define SD_BUS				SD_BUS_SDIO
#endif


/**
 * @brief Sets the bus up the first time it is called and gives the card. The card is not started yet: the
 *        application calls pifSd_Start() on it, after a card change as well.
 * @return The card, or NULL when the bus could not be set up at all.
 */
PifSd *boardSdGetCard(void);


#endif	/* BOARD_SD_H */
