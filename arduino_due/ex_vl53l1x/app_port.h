#ifndef APP_PORT_H
#define APP_PORT_H


#include "communication/pif_i2c.h"
#include "core/pif_log.h"
#include "display/pif_led.h"
#include "sensor/range/pif_vl53l1x.h"


// The log, the two tasks of the UART, the reading task of the sensor, the report task and the
// blink of the LED.
#define TASK_SIZE				6

// The Arduino Wire library rather than the TWI driver of i2c.c next to this folder. Comment it out
// to use that one instead; both are wired up in port_main.cpp.
#define USE_I2C_WIRE


extern PifI2cPort g_i2c_port;
extern PifLed g_led_l;
extern PifVl53l1x g_vl53l1x;


BOOL portSetup();
BOOL appSetup();

/**
 * @brief Puts the edge interrupt of GPIO1 on pifVl53l1x_sigReceiveInterrupt(). Call it once the
 *        instance is set up, since the interrupt reaches into it.
 */
void portVl53l1xAttachInterrupt();


#endif	// APP_PORT_H
