#include "ex_dht11.h"
#include "app_port.h"

#include <MsTimer2.h>


#define PIN_LED_L				13

#define PIN_DHT11_DATA			9		// The S pin of the KY-015. The module brings its own 10k pull up.

#define UART_LOG_BAUDRATE		115200


// ======================================================================
// KY-015 (DHT11)
//
// The protocol:
//   the MCU pulls the line LOW for 18 ms or more and lets it go    <- portDht11Start()
//   the sensor answers with 80 us LOW and 80 us HIGH               <- portDht11Read()
//   40 bits follow, each one 50 us LOW and then a HIGH of
//   26~28 us for a '0' or 70 us for a '1'
//   five bytes: RH integer, RH decimal, T integer, T decimal, checksum
//
// The 20 ms of the start pulse is handed to the scheduler: the port only pulls the line
// down and the application comes back DHT11_START_LOW_MS later. The 40 bit window cannot
// be split the same way. Telling 26 us from 70 us is finer than one pass of the task
// manager, so interrupts are held off for all of it, about 5 ms.
//
// A Mega is no better at this than a Nano, as it is the same 16 MHz AVR core. While
// interrupts are off the Timer2 overflow behind MsTimer2 is missed, so pif's 1 ms tick
// loses up to 5 counts every measurement. Nothing in this example keeps time from that
// tick but the timestamps of the log, which is why the period is left at 2 s here.
//
// micros() is not used for the measurement. With interrupts off the Timer0 overflow count
// stops being updated, so micros() skips an overflow and gives a wild value. Loop passes
// are counted instead, and the HIGH of a bit is compared with the 50 us LOW just before
// it. Two counts from the same loop, so the decision holds whatever the clock or the
// optimizer does with that loop.
// ======================================================================

#define DHT11_WAIT_LIMIT		2000	// Ceiling of the level wait. With no sensor on the pin it leaves here.

/// **D9 of a Mega is PH6.** On a Nano the same D9 is PB1. Change this along with
/// PIN_DHT11_DATA: a wrong port still compiles and then reads a pin that never moves, so
/// every frame fails. digitalRead() is not used because one call takes close to 4 us,
/// which is too coarse to cut 26 us from 70 us.
#define DHT11_LEVEL()			(PINH & _BV(PH6))


/**
 * @brief Counts loop passes while the line stays at the given level.
 * @param high TRUE to wait out a HIGH, FALSE to wait out a LOW.
 * @return The count, or 0 when the level did not change before the ceiling.
 */
static uint16_t _dht11Wait(BOOL high)
{
	uint16_t count = 0;

	while (((DHT11_LEVEL() != 0) ? TRUE : FALSE) == high) {
		if (++count >= DHT11_WAIT_LIMIT) return 0;
	}
	return count;
}

static uint16_t actLogSendData(PifUart* p_uart, uint8_t* p_buffer, uint16_t size)
{
	(void)p_uart;

	return Serial.write((char *)p_buffer, size);
}

static uint32_t actIrqDisable()
{
	uint8_t sreg = SREG;

	cli();
	return sreg;
}

static void actIrqRestore(uint32_t state)
{
	SREG = (uint8_t)state;
}

static uint32_t taskLedToggle(PifTask* p_task)
{
	static BOOL sw_led = FALSE;

	(void)p_task;

	digitalWrite(PIN_LED_L, sw_led);
	sw_led ^= 1;
	return 0;
}

static void sysTickHook()
{
	pif_sigTimer1ms();
}

void portDht11Start()
{
	pinMode(PIN_DHT11_DATA, OUTPUT);
	digitalWrite(PIN_DHT11_DATA, LOW);
}

BOOL portDht11Read(uint8_t* p_data)
{
	uint8_t data[DHT11_DATA_SIZE];
	uint16_t low, high;
	uint8_t i, bit, value;
	uint32_t irq;
	BOOL ok = FALSE;

	// Let the line go. The 10k pull up of the KY-015 board takes it HIGH.
	pinMode(PIN_DHT11_DATA, INPUT);

	irq = pif_IrqDisable();

	// 20~40 us of HIGH after letting go, and then the sensor starts its answer.
	if (!_dht11Wait(TRUE)) goto done;		// until the sensor pulls the line down
	if (!_dht11Wait(FALSE)) goto done;		// the 80 us LOW of the answer
	if (!_dht11Wait(TRUE)) goto done;		// the 80 us HIGH of the answer

	for (i = 0; i < DHT11_DATA_SIZE; i++) {
		value = 0;
		for (bit = 0; bit < 8; bit++) {
			low = _dht11Wait(FALSE);		// the 50 us LOW in front of the bit
			if (!low) goto done;
			high = _dht11Wait(TRUE);		// 26~28 us for a '0', 70 us for a '1'
			if (!high) goto done;

			value <<= 1;
			if (high > low) value |= 1;		// the bit is longer than its own 50 us LOW
		}
		data[i] = value;
	}
	ok = TRUE;

done:
	pif_IrqRestore(irq);

	if (!ok) return FALSE;

	// The checksum is the sum of the four bytes in front of it.
	if (data[4] != (uint8_t)(data[0] + data[1] + data[2] + data[3])) return FALSE;

	for (i = 0; i < DHT11_DATA_SIZE; i++) p_data[i] = data[i];
	return TRUE;
}

//The setup function is called once at startup of the sketch
BOOL portSetup()
{
	static PifUart s_uart_log;

	pinMode(PIN_LED_L, OUTPUT);
	pinMode(PIN_DHT11_DATA, INPUT);		// The line idles HIGH on the pull up of the module.

	MsTimer2::set(1, sysTickHook);
	MsTimer2::start();

	Serial.begin(UART_LOG_BAUDRATE);

	// portDht11Read() guards its 40 bit window with these, and so do the critical sections
	// inside pif.
	pif_act_irq_disable = actIrqDisable;
	pif_act_irq_restore = actIrqRestore;

	if (!pifTaskManager_Init(TASK_SIZE, 0)) return FALSE;

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, UART_LOG_BAUDRATE)) return FALSE;
	if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
	s_uart_log.act_send_data = actLogSendData;

	pifLog_Init();
	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;												// 256bytes

	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 500000, taskLedToggle, NULL, TRUE)) return FALSE;	// 500ms
	return TRUE;
}
