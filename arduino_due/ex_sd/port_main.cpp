#include "ex_sd.h"
#include "app_port.h"

#include "storage/pif_sd_spi.h"

#include <SPI.h>


#define PIN_LED_L				13

#define UART_LOG_BAUDRATE		115200

/// Chip select of the card. D9 (PC21) is a plain digital pin with no SPI role of its own, so it cannot be
/// confused with one of the hardware chip selects the SPI library drives (D4, D10, D52 and pin 78).
#define SD_SPI_CS_PIN			9

/// The SPI clock of the Due is MCK / divider with MCK at 84MHz. 210 gives 400kHz, which is the fastest a card
/// takes until it has been identified; 4 gives 21MHz, the fastest step at or below the 25MHz a card takes in
/// its default speed mode.
#define SD_SPI_DIV_SLOW			210
#define SD_SPI_DIV_FAST			4


static PifSdSpi s_sd;
static BOOL s_sd_ready;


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

static void _actSdSelect(PifSdSpi *p_owner, BOOL select)
{
	(void)p_owner;

	digitalWrite(SD_SPI_CS_PIN, select ? LOW : HIGH);
}

/**
 * @fn _actSdTransfer
 * @brief Drives SPI0 through the Arduino SPI library for pif_sd_spi, which does the card protocol in its SPI
 *        mode.
 *
 * Nothing but an SPI port and one free pin for the chip select is needed, and every line is on a header, so
 * this works on a Due as it comes. It holds the CPU while the card works, which is what the pifSd_ functions
 * say they do.
 */
static void _actSdTransfer(PifSdSpi *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	size_t i;
	uint8_t in;

	(void)p_owner;

	// A card that is only being clocked, to let it finish something or to wake it, is sent 0xFF.
	for (i = 0; i < size; i++) {
		in = SPI.transfer(p_write ? p_write[i] : 0xFF);
		if (p_read) p_read[i] = in;
	}
}

static void _actSdSetClock(PifSdSpi *p_owner, BOOL fast)
{
	(void)p_owner;

	SPI.setClockDivider(fast ? SD_SPI_DIV_FAST : SD_SPI_DIV_SLOW);
}

extern "C" {
	int sysTickHook()
	{
		pif_sigTimer1ms();
		pifTimerManager_sigTick(&g_timer_1ms);
		return 0;
	}
}

PifSd *boardSdGetCard(void)
{
	if (!s_sd_ready) {
		pinMode(SD_SPI_CS_PIN, OUTPUT);
		digitalWrite(SD_SPI_CS_PIN, HIGH);
		SPI.begin();
		SPI.setBitOrder(MSBFIRST);
		SPI.setDataMode(SPI_MODE0);
		SPI.setClockDivider(SD_SPI_DIV_SLOW);
		s_sd_ready = pifSdSpi_Init(&s_sd, PIF_ID_AUTO, _actSdSelect, _actSdTransfer, _actSdSetClock);
		if (!s_sd_ready) return NULL;
	}
	return &s_sd.parent;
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

    // The card test prints six lines in one run of its task, about 320 bytes, and the transmit buffer
    // below holds 256. Nothing empties it while the test holds the task -- a card works with the CPU
    // waiting on it -- so without somewhere to wait the last line would be dropped.
    if (!pifLog_InitHeap(1024)) return FALSE;											// 1024bytes
	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;										// 256bytes

    if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;
	return TRUE;
}
