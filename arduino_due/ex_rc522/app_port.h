#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_timer_manager.h"
#include "display/pif_led.h"
#include "sensor/rfid/pif_rc522.h"


#define TASK_SIZE				4
#define TIMER_1MS_SIZE			1


extern PifLed g_led_l;
extern PifTimerManager g_timer_1ms;


BOOL portSetup();
BOOL appSetup();

/**
 * @brief Sets the bus up the first time it is called and gives the reader of the board, already reset and
 *        set up for ISO/IEC 14443-3 Type A. Polling is not started yet: the application calls
 *        pifRc522_StartDetect().
 *
 * Everything above the port works on the PifRc522 this gives and never learns which bus it is on. On the
 * usual RC522 board that bus is SPI, because the board ties the EA pin of the chip low; a board that pulls
 * EA high speaks I2C instead and pif_rc522_i2c fills the same PifRc522 in, with nothing changed above the
 * port.
 * @return The reader, or NULL when the bus or the chip could not be set up.
 */
PifRc522 *boardRc522Get(void);


#endif	// APP_PORT_H
