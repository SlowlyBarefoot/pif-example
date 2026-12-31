#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_timer_manager.h"
#include "display/pif_led.h"
#include "storage/pif_nor_flash.h"


#define TASK_SIZE				4
#define TIMER_1MS_SIZE			1


extern PifLed g_led_l;
extern PifTimerManager g_timer_1ms;


BOOL portSetup();
BOOL appSetup();

/**
 * @brief Sets the bus up the first time it is called and gives the flash of the board, found and ready.
 *
 * Unlike a card, a serial NOR flash needs no starting: pifNorFlash_Init() reads its JEDEC ID and that is the
 * whole of it, so there is nothing for the application to call afterwards and nothing to call again. A chip
 * that is not wired, or wired wrong, is a NULL here and not a retry.
 * @return The flash, or NULL when the bus could not be set up or nothing answered on it.
 */
PifNorFlash *boardNorFlashGet(void);

/// The clock the bus is actually being driven at, which is PIF_NOR_FLASH_SPI_HZ rounded to a divider the Due
/// has. What the timings in the log are to be read against.
uint32_t boardNorFlashHz(void);


#endif	// APP_PORT_H
