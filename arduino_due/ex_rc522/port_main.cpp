#include "ex_rc522.h"
#include "app_port.h"

#include "sensor/rfid/pif_rc522_spi.h"

#include <SPI.h>


#define PIN_LED_L				13

#define UART_LOG_BAUDRATE		115200

/// Chip select of the reader, the pin its board calls SDA. D9 (PC21) is a plain digital pin with no SPI role
/// of its own, so it cannot be confused with one of the hardware chip selects the SPI library drives (D4,
/// D10, D52 and pin 78).
#define RC522_CS_PIN			9

/// NRSTPD of the chip, the pin its board calls RST. Held high for the chip to run. Leaving it out works as
/// well, since pifRc522_Reset() falls back on the soft reset command, but then a chip that has locked up
/// cannot be brought back.
#define RC522_RST_PIN			8

/// The SPI clock of the Due is MCK / divider with MCK at 84MHz. 12 gives 7MHz, the fastest step at or below
/// the 10MHz the MFRC522 takes.
#define RC522_SPI_DIV			12

/// How long the chip is left after NRSTPD goes high before the bus is used. The oscillator of the board
/// takes some of this; the rest is to be safe on a board whose crystal is slow to run up.
#define RC522_POWER_UP_MS		50


static PifSpiPort s_rc522_port;
static PifRc522 s_rc522;
static BOOL s_rc522_ready;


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
/**
 * @fn _actRc522Select
 * @brief The chip select of the MFRC522. pif_spi holds it low from the first byte of a frame to the last:
 *        the chip answers a read one byte late, so a frame that is cut in two loses the answer.
 */
static void _actRc522Select(PifSpiDevice *p_owner, BOOL select)
{
	(void)p_owner;

	digitalWrite(RC522_CS_PIN, select ? LOW : HIGH);
}

/**
 * @fn _actRc522Transfer
 * @brief Drives SPI0 through the Arduino SPI library for pif_rc522_spi, which builds the address byte of
 *        the chip and repeats it the way a multi byte read of the MFRC522 wants.
 *
 * Nothing but an SPI port and two free pins is needed, and every line is on a header, so this works on a Due
 * as it comes.
 */
static BOOL _actRc522Transfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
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

static void _actRc522Reset(SWITCH state)
{
	digitalWrite(RC522_RST_PIN, state ? HIGH : LOW);
}

extern "C" {
	int sysTickHook()
	{
		pif_sigTimer1ms();
		pifTimerManager_sigTick(&g_timer_1ms);
		return 0;
	}
}

PifRc522 *boardRc522Get(void)
{
	if (s_rc522_ready) return &s_rc522;

	pinMode(RC522_CS_PIN, OUTPUT);
	digitalWrite(RC522_CS_PIN, HIGH);
	pinMode(RC522_RST_PIN, OUTPUT);
	digitalWrite(RC522_RST_PIN, HIGH);
	delay(RC522_POWER_UP_MS);

	SPI.begin();
	SPI.setBitOrder(MSBFIRST);
	SPI.setDataMode(SPI_MODE0);
	SPI.setClockDivider(RC522_SPI_DIV);

	if (!pifSpiPort_Init(&s_rc522_port, PIF_ID_AUTO, 1)) return NULL;
	s_rc522_port.act_select = _actRc522Select;
	s_rc522_port.act_transfer = _actRc522Transfer;
	// This adds the chip to the port, resets it and sets it up, so it holds the CPU for some tens of ms.
	if (!pifRc522Spi_Init(&s_rc522, PIF_ID_AUTO, &s_rc522_port, NULL, NULL)) return NULL;
	// Set after the init, which clears the instance: from here on a reset is the hard one.
	s_rc522.act_reset = _actRc522Reset;

	s_rc522_ready = TRUE;
	return &s_rc522;
}

BOOL portSetup()
{
	static PifUart s_uart_log;

	pinMode(PIN_LED_L, OUTPUT);

	Serial.begin(UART_LOG_BAUDRATE);

    if (!pifTaskManager_Init(TASK_SIZE, 1)) return FALSE;

    if (!pifTimerManager_Init(&g_timer_1ms, PIF_ID_AUTO, 1000, TIMER_1MS_SIZE)) return FALSE;	// 1000us

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, UART_LOG_BAUDRATE)) return FALSE;
    if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
    s_uart_log.act_send_data = actLogSendData;

    pifLog_Init();
	// 512 rather than the 256 of the other examples: no task runs while the setups do, so every line
	// they write waits here, and a block dump is a long line.
	if (!pifLog_AttachUart(&s_uart_log, 512)) return FALSE;										// 512bytes

    if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;
	return TRUE;
}
