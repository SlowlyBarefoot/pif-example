#include "ex_sd_fatfs.h"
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

static uint16_t actLogReceiveData(PifUart *p_uart, uint8_t *p_data, uint16_t size)
{
	uint16_t i;
	int data;

	(void)p_uart;

	for (i = 0; i < size; i++) {
		data = Serial.read();
		if (data < 0) break;
		p_data[i] = (uint8_t)data;
	}
	return i;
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
    if (!pifUart_AttachRxTask(&s_uart_log, PIF_ID_AUTO, TM_PERIOD, 200000, NULL)) return FALSE;	// 200ms
    s_uart_log.act_receive_data = actLogReceiveData;
    s_uart_log.act_send_data = actLogSendData;

    // A command that prints many lines at once fills this faster than the UART empties it, and it has no
    // chance to empty while the command holds the task. "cat" is the one here: 64 lines of a text file, each
    // kept as 3 bytes of header and its text, so 4KB carries a file of ordinary line lengths whole. The
    // lines that do not fit are lost, which is why "cat" reads pifLog_DropCount() and says so.
    pifLog_InitHeap(4096);
	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;										// 256bytes

    if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;
	return TRUE;
}
