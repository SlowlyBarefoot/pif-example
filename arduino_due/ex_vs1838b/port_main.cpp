#include "ex_vs1838b.h"
#include "app_port.h"


#define PIN_LED_L				13

// OUT of the VS-1838B. VCC goes to 3.3V and GND to GND; the Due is not 5V tolerant on its inputs.
// Any digital pin of the Due takes an interrupt, so the pin is free to move.
#define PIN_IR_OUT				22

#define UART_LOG_BAUDRATE		115200


static uint16_t actLogSendData(PifUart* p_uart, uint8_t* p_buffer, uint16_t size)
{
	(void)p_uart;

    return Serial.write((char *)p_buffer, size);
}

// Both edges of the output of the receiver. The pin is read rather than a level of our own toggled: one
// edge the CPU misses would otherwise leave the level upside down for good.
static void _isrIrReceive()
{
	pifVs1838b_sigEdge(&g_vs1838b, digitalRead(PIN_IR_OUT), micros());
}

static uint32_t taskLedToggle(PifTask* p_task)
{
	static BOOL swLed = FALSE;

	(void)p_task;

	digitalWrite(PIN_LED_L, swLed);
	swLed ^= 1;
	return 0;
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
	pinMode(PIN_IR_OUT, INPUT_PULLUP);

	Serial.begin(UART_LOG_BAUDRATE); //Doesn't matter speed

    if (!pifTaskManager_Init(TASK_SIZE, 0)) return FALSE;

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, UART_LOG_BAUDRATE)) return FALSE;
    if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
	s_uart_log.act_send_data = actLogSendData;

    pifLog_Init();
	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;												// 256bytes

    if (!pifVs1838b_Init(&g_vs1838b, PIF_ID_AUTO, NULL)) return FALSE;
    // After the receiver is set up, so that the first edge finds it ready.
    attachInterrupt(PIN_IR_OUT, _isrIrReceive, CHANGE);

    if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 500000, taskLedToggle, NULL, TRUE)) return FALSE;	// 500ms
	return TRUE;
}
