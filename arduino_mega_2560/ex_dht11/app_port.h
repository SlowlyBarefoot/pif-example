#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_task_manager.h"


// The DHT11 reader, the LED heartbeat and the UART transmitter. pifLog_AttachUart() adds no
// task of its own: with no log buffer and no PIF_LOG_COMMAND, a line goes straight into the
// transmit buffer and leaves on the UART task.
#define TASK_SIZE				3

/// Bytes of one DHT11 frame: RH integer, RH decimal, T integer, T decimal, checksum.
#define DHT11_DATA_SIZE			5
/// The DHT11 wants the start pulse to be LOW for at least 18 ms. The application waits this
/// long between portDht11Start() and portDht11Read() rather than blocking inside the port.
#define DHT11_START_LOW_MS		20


/**
 * @brief Begins the start pulse: pulls the data line LOW and returns at once.
 *
 * portDht11Read() must follow DHT11_START_LOW_MS later. Nothing holds the line down but the
 * pin itself, so the wait belongs to the scheduler and not to this function.
 */
void portDht11Start();

/**
 * @brief Lets the line go and receives the 40 bits that answer, with interrupts held off.
 * @param p_data Receives DHT11_DATA_SIZE bytes. Left untouched on failure.
 * @return TRUE when the frame arrived whole and its checksum adds up, otherwise FALSE.
 *
 * It takes about 5 ms and is the one part of the measurement that cannot be split across
 * task releases. Do not call it again right after a failure: the sensor needs its second.
 */
BOOL portDht11Read(uint8_t* p_data);


BOOL portSetup();
BOOL appSetup();


#endif	// APP_PORT_H
