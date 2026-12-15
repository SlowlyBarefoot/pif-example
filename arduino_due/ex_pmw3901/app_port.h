#ifndef APP_PORT_H
#define APP_PORT_H


#include "communication/pif_spi.h"
#include "core/pif_log.h"
#include "display/pif_led.h"
#include "sensor/flow/pif_pmw3901.h"


// The log, the two tasks of the UART, the reading task of the sensor, the report task and the
// blink of the LED.
#define TASK_SIZE				6


extern PifSpiPort g_spi_port;
extern PifLed g_led_l;
extern PifPmw3901 g_pmw3901;


BOOL portSetup();
BOOL appSetup();

/**
 * @brief Puts the edge interrupt of the MOTION pin on pifPmw3901_sigReceiveMotion(). Call it once
 *        the instance has its reading task, since that is what the interrupt brings forward.
 */
void portPmw3901AttachInterrupt();


#endif	// APP_PORT_H
