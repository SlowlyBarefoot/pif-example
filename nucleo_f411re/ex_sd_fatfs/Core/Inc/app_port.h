#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_timer_manager.h"
#include "storage/pif_sd.h"


#define TASK_SIZE				4
#define TIMER_1MS_SIZE			1

/* Which bus the card is reached by. Everything above the port works on the PifSd that boardSdGetCard()
 * gives and never learns which one it is, which is the point of the example: app_main.c is the same file
 * either way. */
#define SD_BUS_SPI				0	/**< SPI2, as ex_sd.ioc has it: SCK PB10, MISO PC2, MOSI PC3. pif_sd_spi */
#define SD_BUS_SDIO				1	/**< The SDIO peripheral of the STM32F411, pif_sd_sdio */

/** Change this line, or hand -DSD_BUS=SD_BUS_SDIO to the compiler. Both work on a Nucleo-F411RE as it comes;
 *  see the README for which pins each one takes. */
#ifndef SD_BUS
#define SD_BUS					SD_BUS_SDIO
#endif


extern PifTimerManager g_timer_1ms;

extern PifTimer *g_timer_led;


uint32_t actMicros();
BOOL portSetup();
BOOL appSetup();

/**
 * @brief Sets the bus up the first time it is called and gives the card of the board. The card is not
 *        started yet: the application calls pifSd_Start() on it, after a card change as well.
 * @return The card, or NULL when the bus could not be set up at all.
 */
PifSd *boardSdGetCard(void);


#endif	// APP_PORT_H
