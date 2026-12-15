#include "ex_pmw3901.h"
#include "app_port.h"

#include <SPI.h>


// Blinks twice a second to say the board is running. The readings go to the log.
#define PIN_LED_L				13

// A PMW3901 breakout, such as the Bitcraze Flow Breakout or the Pimoroni PMW3901.
//
// The chip runs at 1.8V to 3.6V and its pins are not 5V tolerant. Most breakouts carry a regulator
// and take 5V on VIN; a bare one has to be fed 3.3V. Either way the Due drives the bus at 3.3V,
// which the chip wants.
//
//   PMW3901         Due
//   VIN       ->    5V or 3.3V, as the board says
//   GND       ->    GND
//   SCK       ->    76 (SCK, also pin 3 of the ICSP header)
//   MOSI      ->    75 (MOSI, pin 4 of the ICSP header)
//   MISO      ->    74 (MISO, pin 1 of the ICSP header)
//   CS        ->    10
//   MOTION    ->    2     (optional, see below)
//
// MOTION goes low when the chip has movement waiting to be read. It saves nothing by itself here,
// since the reading task reads the chip every period anyway, but it brings that task forward to
// the moment the movement arrives instead of leaving it to its next period.
#define PMW3901_CS_PIN			10
#define PMW3901_MOTION_PIN		2

// The edge MOTION makes when there is movement waiting: the pin is active low, so it falls. A
// board that inverts it wants RISING, and CHANGE works whichever way it is. Getting it wrong costs
// nothing but the movement arriving at the period of the reading task rather than at once.
#define PMW3901_MOTION_EDGE		FALLING

// The master clock the SPI divider of the Due divides. _actSpiSetup() turns the clock a device
// asks for into that divider.
#define SPI_MASTER_CLOCK		84000000UL

#define UART_LOG_BAUDRATE		115200


#ifdef PIF_DEBUG

static void actTaskYield()
{
	static BOOL state = FALSE;
	digitalWrite(52, state);
	state ^= 1;
}

#endif

// What the command line is typed into. The receive task calls it, and it takes whatever the serial
// port has at that moment rather than waiting for a whole line.
static uint16_t actLogReceiveData(PifUart *p_uart, uint8_t *p_data, uint16_t size)
{
	int i, data;

	(void)p_uart;

	for (i = 0; i < size; i++) {
		data = Serial.read();
		if (data < 0) break;
		p_data[i] = data;
	}
	return i;
}

static uint16_t actLogSendData(PifUart *p_uart, uint8_t *p_buffer, uint16_t size)
{
	(void)p_uart;

    return Serial.write((char *)p_buffer, size);
}

static void actLedLState(PifId id, uint32_t state)
{
	(void)id;

	digitalWrite(PIN_LED_L, state & 1);
}

/**
 * @fn _actSpiSelect
 * @brief The chip select of the PMW3901. The driver holds it low across a whole conversation -- an
 *        address, a wait of 35us and then the data -- so nothing here may shorten one.
 */
static void _actSpiSelect(PifSpiDevice *p_owner, BOOL select)
{
	(void)p_owner;

	digitalWrite(PMW3901_CS_PIN, select ? LOW : HIGH);
}

/**
 * @fn _actSpiTransfer
 * @brief Moves bytes on SPI0 through the Arduino SPI library, with every chip select left as it is.
 *
 * SPI.transfer() drives the hardware chip select of the library as well, which is a pin of its own
 * (78) and not the one above. Nothing is wired to it, so it goes up and down to no effect.
 */
static BOOL _actSpiTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	size_t i;
	uint8_t in;

	(void)p_owner;

	for (i = 0; i < size; i++) {
		in = SPI.transfer(p_write ? p_write[i] : 0x00);
		if (p_read) p_read[i] = in;
	}
	return TRUE;
}

/**
 * @fn _actSpiSetup
 * @brief Puts the bus in the shape the device asked for: its clock and its mode.
 *
 * pif_spi calls this with every chip select high, before the device's own goes low, and only when
 * what the device wants is not what the bus was left at. The PMW3901 asks for SPI mode 3 and 2MHz
 * at most, and both come from the driver rather than from this file.
 *
 * The mode has to go through the SPI_MODEn names. On the SAM they are not 0 to 3 in that order --
 * SPI_MODE1 is 0x00 and SPI_MODE3 is 0x01 -- so a mode number handed straight to setDataMode()
 * would quietly select the wrong one.
 */
static void _actSpiSetup(PifSpiDevice *p_owner)
{
	uint32_t div;

	if (p_owner->_hz) {
		// Rounded up, so the bus is never driven faster than the device asked for.
		div = (SPI_MASTER_CLOCK + p_owner->_hz - 1) / p_owner->_hz;
		if (div < 1) div = 1;
		if (div > 255) div = 255;
		SPI.setClockDivider((uint8_t)div);
	}

	switch (p_owner->_mode) {
	case 0:		SPI.setDataMode(SPI_MODE0);	break;
	case 1:		SPI.setDataMode(SPI_MODE1);	break;
	case 2:		SPI.setDataMode(SPI_MODE2);	break;
	default:	SPI.setDataMode(SPI_MODE3);	break;
	}
}

// Nothing is read from the chip here: the signal only brings the reading task forward, and the task
// is what talks to the chip.
static void _isrMotion()
{
	pifPmw3901_sigReceiveMotion(&g_pmw3901);
}

void portPmw3901AttachInterrupt()
{
	attachInterrupt(digitalPinToInterrupt(PMW3901_MOTION_PIN), _isrMotion, PMW3901_MOTION_EDGE);
}

extern "C" {
	int sysTickHook()
	{
		pif_sigTimer1ms();
		return 0;
	}
}

BOOL portSetup()
{
	static PifUart s_uart_log;

	pinMode(PIN_LED_L, OUTPUT);
	pinMode(PMW3901_MOTION_PIN, INPUT_PULLUP);		// MOTION is an open output on some boards
#ifdef PIF_DEBUG
	pinMode(52, OUTPUT);
#endif

	// High before the pin is an output, so the chip is never selected by the pin coming up low.
	digitalWrite(PMW3901_CS_PIN, HIGH);
	pinMode(PMW3901_CS_PIN, OUTPUT);

	Serial.begin(UART_LOG_BAUDRATE);

	SPI.begin();
	SPI.setBitOrder(MSBFIRST);
	// The clock and the mode are not set here: _actSpiSetup() puts on the bus what the driver asks
	// for, which is where the chip's 2MHz and its mode 3 are written down.

    // No timer callbacks: the blink of the LED is a task, and nothing else here wants a timer.
    if (!pifTaskManager_Init(TASK_SIZE, 0)) return FALSE;

#ifdef PIF_DEBUG
	pif_act_task_yield = actTaskYield;
#endif

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, UART_LOG_BAUDRATE)) return FALSE;
    if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
	// 50ms rather than the 200ms of exTerminal. What is typed only reaches the command line when
	// this task runs, and a quarter of a second between a key and its echo is felt.
	if (!pifUart_AttachRxTask(&s_uart_log, PIF_ID_AUTO, TM_PERIOD, 50000, NULL)) return FALSE;	// 50ms
    s_uart_log.act_receive_data = actLogReceiveData;
    s_uart_log.act_send_data = actLogSendData;

    pifLog_Init();
	// 512 rather than the 256 of the other examples: the banner and the lines appSetup() writes
	// come to more than 256 bytes, and nothing drains the buffer until the transmit task runs,
	// which is only after both setups are through.
	if (!pifLog_AttachUart(&s_uart_log, 512)) return FALSE;										// 512bytes

    if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;

    if (!pifSpiPort_Init(&g_spi_port, PIF_ID_AUTO, 1)) return FALSE;
    g_spi_port.act_select = _actSpiSelect;
    g_spi_port.act_transfer = _actSpiTransfer;
    g_spi_port.act_setup = _actSpiSetup;
	return TRUE;
}
