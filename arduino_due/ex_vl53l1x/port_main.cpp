#include "ex_vl53l1x.h"
#include "app_port.h"

#ifdef USE_I2C_WIRE
	#include <Wire.h>
#else
	#include "../i2c.h"
#endif


// Blinks twice a second to say the board is running. The measurements go to the log.
#define PIN_LED_L				13

// A VL53L1X breakout, such as the GY-53L1 or the Pololu board.
//
// The chip runs at 2.6V to 3.5V and its pins are not 5V tolerant. A breakout with a regulator and
// level shifters takes 5V on VIN; a bare one has to be fed 3.3V. Either way the Due drives the bus
// at 3.3V, which the chip wants.
//
//   VL53L1X         Due
//   VIN       ->    3.3V (5V only on a board with a regulator)
//   GND       ->    GND
//   SDA       ->    20
//   SCL       ->    21
//   GPIO1     ->    2     (optional, see below)
//   XSHUT     ->    3     (optional, see below)
//
// GPIO1 goes to its active level when a measurement is ready. It saves nothing by itself here,
// since the reading task asks the device over I2C anyway, but it brings that task forward to the
// moment the measurement arrives instead of leaving it to its next period.
//
// XSHUT holds the chip in reset while it is low. Most breakouts pull it up, so the chip runs
// without it; driving it makes the state after a reset of the Due the same as after a power-up,
// and it is what lets several of these share a bus (see the README).
#define PIN_TOF_GPIO1			2
#define PIN_TOF_XSHUT			3

// The edge GPIO1 makes when a measurement is ready, with the polarity the device starts in: the pin
// is active high, so it rises. A board wired the other way round wants FALLING, and CHANGE works
// whichever way it is. Getting it wrong costs nothing but the measurements arriving at the period
// of the reading task rather than at the moment they are ready.
#define TOF_INTERRUPT_EDGE		RISING

// How long XSHUT is held low, and how long the chip is left after it is let go. The firmware is up
// 1.2ms after the supply is, and pifVl53l1x_Init() waits for it as well.
#define TOF_RESET_MS			10
#define TOF_BOOT_MS				5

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

static uint16_t actLogSendData(PifUart* p_uart, uint8_t* p_buffer, uint16_t size)
{
	(void)p_uart;

    return Serial.write((char *)p_buffer, size);
}

static void actLedLState(PifId id, uint32_t state)
{
	(void)id;

	digitalWrite(PIN_LED_L, state & 1);
}

static PifI2cReturn actI2cWrite(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size)
{
#ifdef USE_I2C_WIRE
	int i;

	Wire.beginTransmission(p_owner->addr);
	if (isize > 0) {
		for (i = isize - 1; i >= 0; i--) {
			Wire.write((iaddr >> (i * 8)) & 0xFF);
		}
	}
    for (i = 0; i < (int)size; i++) {
    	Wire.write(p_data[i]);
    }
    if (Wire.endTransmission() != 0) {
		pif_error = E_TRANSFER_FAILED;
		return IR_ERROR;
	}
#else
	if (!I2C_WriteAddr(I2C_PORT_0, p_owner->addr, iaddr, isize, p_data, size)) return IR_ERROR;
#endif
    return IR_COMPLETE;
}

static PifI2cReturn actI2cRead(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size)
{
#ifdef USE_I2C_WIRE
	int i;
	uint8_t count;

	if (isize > 0) {
		Wire.beginTransmission(p_owner->addr);
		for (i = isize - 1; i >= 0; i--) {
			Wire.write((iaddr >> (i * 8)) & 0xFF);
		}
	    if (Wire.endTransmission() != 0) {
			pif_error = E_TRANSFER_FAILED;
			return IR_ERROR;
		}
	}

    count = Wire.requestFrom(p_owner->addr, (uint8_t)size);
    if (count < size) {
		pif_error = E_TRANSFER_FAILED;
		return IR_ERROR;
	}

    for (i = 0; i < (int)size; i++) {
    	p_data[i] = Wire.read();
    }
#else
	if (!I2C_ReadAddr(I2C_PORT_0, p_owner->addr, iaddr, isize, p_data, size)) return IR_ERROR;
#endif
    return IR_COMPLETE;
}

// Nothing is read from the device here: the signal only brings the reading task forward, and the
// task is what talks to the device.
static void _isrDataReady()
{
	pifVl53l1x_sigReceiveInterrupt(&g_vl53l1x);
}

void portVl53l1xAttachInterrupt()
{
	attachInterrupt(digitalPinToInterrupt(PIN_TOF_GPIO1), _isrDataReady, TOF_INTERRUPT_EDGE);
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
	pinMode(PIN_TOF_GPIO1, INPUT);
#ifdef PIF_DEBUG
	pinMode(52, OUTPUT);
#endif

	// The chip is held in reset and let go here rather than left to whatever the pull-up of the
	// board did, so that a reset of the Due leaves the chip in the state a power-up would.
	pinMode(PIN_TOF_XSHUT, OUTPUT);
	digitalWrite(PIN_TOF_XSHUT, LOW);
	delay(TOF_RESET_MS);
	digitalWrite(PIN_TOF_XSHUT, HIGH);
	delay(TOF_BOOT_MS);

	Serial.begin(UART_LOG_BAUDRATE);

#ifdef USE_I2C_WIRE
	Wire.begin();
	// The chip takes 400kHz, and the setup writes 91 registers one at a time, so the faster clock
	// is worth having.
	Wire.setClock(400000);
#else
	I2C_Init(I2C_PORT_0, I2C_CLOCK_400KHz);
#endif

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
	// 512 rather than the 256 of the other examples: the banner and the two lines appSetup() writes
	// come to more than 256 bytes, and nothing drains the buffer until the transmit task runs,
	// which is only after both setups are through.
	if (!pifLog_AttachUart(&s_uart_log, 512)) return FALSE;										// 512bytes

    if (!pifLed_Init(&g_led_l, PIF_ID_AUTO, 1, actLedLState)) return FALSE;

    if (!pifI2cPort_Init(&g_i2c_port, PIF_ID_AUTO, 1)) return FALSE;
    g_i2c_port.act_read = actI2cRead;
    g_i2c_port.act_write = actI2cWrite;
	return TRUE;
}
