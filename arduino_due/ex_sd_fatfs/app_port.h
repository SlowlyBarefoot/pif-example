#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_timer_manager.h"
#include "display/pif_led.h"
#include "storage/pif_sd.h"


#define TASK_SIZE				5
#define TIMER_1MS_SIZE			1


extern PifLed g_led_l;
extern PifTimerManager g_timer_1ms;


BOOL portSetup();
BOOL appSetup();

/**
 * @brief Sets the bus up the first time it is called and gives the card of the board. The card is not
 *        started yet: the application calls pifSd_Start() on it, after a card change as well.
 *
 * Everything above the port works on the PifSd this gives and never learns which bus it is on. On a Due that
 * bus is SPI; the Nucleo-F411RE example (pif-example/nucleo_f411re/ex_sd) puts the same application over
 * pif_sd_sdio instead, with nothing changed above the port.
 * @return The card, or NULL when the bus could not be set up at all.
 */
PifSd *boardSdGetCard(void);


#endif	// APP_PORT_H
