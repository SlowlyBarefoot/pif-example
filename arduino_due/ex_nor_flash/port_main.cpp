#include "ex_nor_flash.h"
#include "app_port.h"

#include "communication/pif_spi.h"

#include <SPI.h>


#define PIN_LED_L				13

#define UART_LOG_BAUDRATE		115200

// A W25Q64 breakout, or any of the serial NOR flashes pif_nor_flash drives: a Winbond W25Q, a Macronix
// MX25L, a GigaDevice GD25Q, an ISSI IS25LP. They all answer the same commands, so the chip is told from
// its JEDEC ID in the log and from nothing in this file.
//
// The Due's SPI is NOT on D11/D12/D13 as it is on an Uno. It comes out on the 6-pin ICSP header only,
// which is also pins 74/75/76.
//
//   W25Q64          Due
//   VCC       ->    3.3V        (see the note below)
//   GND       ->    GND
//   CLK       ->    76 (SCK,  pin 3 of the ICSP header)
//   DI (MOSI) ->    75 (MOSI, pin 4 of the ICSP header)
//   DO (MISO) ->    74 (MISO, pin 1 of the ICSP header)
//   CS        ->    9
//   WP, HOLD  ->    3.3V        (tie them high; a breakout usually does it already)
//
// The chip is a 2.7V to 3.6V part and its pins are not 5V tolerant, so it goes on 3.3V. The Due drives
// every pin at 3.3V, which is what the chip wants: no level shifting anywhere. A breakout sold for an
// Uno may carry a regulator and a shifter and expect 5V on VCC -- read the board before wiring it.
//
// WP and HOLD are active low. Left floating they usually read high and the chip works, and then one day
// they do not; a program or an erase that goes nowhere with no error is what a floating WP looks like.
#define FLASH_CS_PIN			9

// D9 (PC21) is a plain digital pin with no SPI role of its own, so it cannot be confused with one of the
// hardware chip selects the SPI library drives (D4, D10, D52 and pin 78).

/// The master clock the SPI divider of the Due divides. The Due runs it at 84MHz.
#define SPI_MASTER_CLOCK		84000000UL

/// Smallest divider the SAM3X takes, and the largest. SPCK is MCK / divider, so these are 84MHz and 329kHz.
#define SPI_DIV_MIN				1
#define SPI_DIV_MAX				255


static PifSpiPort s_spi;			// the bus, with the flash the only thing on it
static PifNorFlash s_flash;
static BOOL s_ready;
static uint32_t s_hz;				// what the divider below actually came to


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
 * @fn _actFlashSelect
 * @brief The chip select of the flash. pif_nor_flash holds it low across a whole command -- the command
 *        byte, three address bytes and then the data -- so nothing here may shorten one.
 */
static void _actFlashSelect(PifSpiDevice *p_owner, BOOL select)
{
	(void)p_owner;

	digitalWrite(FLASH_CS_PIN, select ? LOW : HIGH);
}

/**
 * @fn _actFlashTransfer
 * @brief Moves bytes on SPI0 through the Arduino SPI library, with every chip select left as it is.
 *
 * SPI.transfer() drives the hardware chip select of the library as well, which is a pin of its own (78) and
 * not the one above. Nothing is wired to it, so it goes up and down to no effect.
 */
static BOOL _actFlashTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	size_t i;
	uint8_t in;

	(void)p_owner;

	// A read sends nothing of its own, and 0xFF is what goes out through the dummy bytes of a fast read as
	// well: the chip ignores both.
	for (i = 0; i < size; i++) {
		in = SPI.transfer(p_write ? p_write[i] : 0xFF);
		if (p_read) p_read[i] = in;
	}
	// SPI.transfer() cannot fail, and it says nothing of the chip: what came back is all there is to go by.
	return TRUE;
}

/**
 * @fn _actFlashSetup
 * @brief Puts the bus in the shape the device asked for. pif_spi calls this with the chip select high.
 *
 * The clock comes from PIF_NOR_FLASH_SPI_HZ of pif_conf.h, which the driver hands to
 * pifSpiPort_AddDevice(): there is no run-time setter for it. The divider is rounded up, so the bus is
 * never driven faster than the chip was said to take.
 *
 * The mode is not set: pif_nor_flash leaves the device at mode 0, which is one of the two a W25Q answers
 * (0 and 3), and portSetup() put the library there before the first byte went out.
 */
static void _actFlashSetup(PifSpiDevice *p_owner)
{
	uint32_t div;

	if (!p_owner->_hz) return;
	div = (SPI_MASTER_CLOCK + p_owner->_hz - 1) / p_owner->_hz;
	if (div < SPI_DIV_MIN) div = SPI_DIV_MIN;
	if (div > SPI_DIV_MAX) div = SPI_DIV_MAX;
	SPI.setClockDivider((uint8_t)div);
	s_hz = SPI_MASTER_CLOCK / div;
}

extern "C" {
	int sysTickHook()
	{
		pif_sigTimer1ms();
		pifTimerManager_sigTick(&g_timer_1ms);
		return 0;
	}
}

uint32_t boardNorFlashHz(void)
{
	return s_hz;
}

PifNorFlash *boardNorFlashGet(void)
{
	if (!s_ready) {
		// High before the pin is an output, so the chip is never selected by the pin coming up low.
		digitalWrite(FLASH_CS_PIN, HIGH);
		pinMode(FLASH_CS_PIN, OUTPUT);

		SPI.begin();
		SPI.setBitOrder(MSBFIRST);
		SPI.setDataMode(SPI_MODE0);

		// The divider the library is left on does not matter: _actFlashSetup() puts the right one there
		// before the first byte goes out.
		if (!pifSpiPort_Init(&s_spi, PIF_ID_AUTO, 1)) return NULL;
		s_spi.act_select = _actFlashSelect;
		s_spi.act_transfer = _actFlashTransfer;
		s_spi.act_setup = _actFlashSetup;

		// 0 for the capacity: taken from the third byte of the JEDEC ID, as nearly every such chip gives it
		// as a power of two. A W25Q64 says 0x17 and so 8MB.
		s_ready = pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_spi, NULL, 0);
		if (!s_ready) return NULL;
	}
	return &s_flash;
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

	// The tests print some twenty lines in one run of the task, well over a kilobyte, and nothing empties
	// the transmit buffer while a test holds the task -- an erase works with the CPU waiting on it. So the
	// log buffer has to hold the lot, or the last of them would be dropped.
	if (!pifLog_InitHeap(2048)) return FALSE;													// 2048bytes
	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;										// 256bytes

	if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;
	return TRUE;
}
