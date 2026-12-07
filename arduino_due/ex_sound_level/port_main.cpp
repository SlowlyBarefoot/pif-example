#include "ex_sound_level.h"
#include "app_port.h"

#include <DueTimer.h>


// The LED shows the state of the detector rather than a heartbeat: the report task on the log is
// what says the board is still running.
#define PIN_LED_L				13

// HW-484, the board a KY-038 is sold on: an electret microphone into an amplifier, whose output is
// AO, and an LM393 comparing it against the potentiometer, whose output is DO.
//
// Power it from 3.3V, not from 5V. The Due is not 5V tolerant, and at 5V the amplifier would put
// up to 5V straight onto an analog input. At 3.3V the microphone is quieter, so the potentiometer
// is turned up to make up for it; if the module has to run at 5V, AO needs a divider and DO one too.
//
//   HW-484          Due
//   +  (VCC)  ->    3.3V
//   G  (GND)  ->    GND
//   AO        ->    A0
//   DO        ->    22
#define PIN_SOUND_AO			A0
#define PIN_SOUND_DO			22

#define UART_LOG_BAUDRATE		115200

#define SAMPLE_PERIOD_US		(1000000 / SOUND_RATE_HZ)


static uint16_t actLogSendData(PifUart* p_uart, uint8_t* p_buffer, uint16_t size)
{
	(void)p_uart;

    return Serial.write((char *)p_buffer, size);
}

// What the command line reads. The receive task polls this; Serial.read() answers -1 when the buffer
// of the core is empty, which is the end of what has come.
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

// One reading per interrupt, handed over as a block of one. A board that fills a DMA buffer would
// hand over the half that has just filled instead; pifSoundLevel sums whatever it is given until a
// window is full either way, so the size of the block is nothing to it.
//
// analogRead() is what holds the rate down. It is here because it is the one call that is certain
// to work on any Due core; driving the ADC in free running mode and reading ADC->ADC_CDR would cost
// a register read and leave room for several times the rate.
static void _isrSample()
{
	int16_t sample = (int16_t)analogRead(PIN_SOUND_AO);

	pifSoundLevel_sigSamples(&g_sound, &sample, 1);
}

void portSoundLed(SWITCH state)
{
	digitalWrite(PIN_LED_L, state);
}

int portSoundDigital()
{
	return digitalRead(PIN_SOUND_DO);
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
	pinMode(PIN_SOUND_DO, INPUT);

	// 12 bits, so a reading runs 0 to 4095 against the 3.3V reference.
	analogReadResolution(12);
	// One reading before the timer starts, so that the channel is already selected and settled when
	// the first interrupt comes.
	analogRead(PIN_SOUND_AO);

	Serial.begin(UART_LOG_BAUDRATE); //Doesn't matter speed

    if (!pifTaskManager_Init(TASK_SIZE, 0)) return FALSE;

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, UART_LOG_BAUDRATE)) return FALSE;
    if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
    if (!pifUart_AttachRxTask(&s_uart_log, PIF_ID_AUTO, TM_PERIOD, 200000, NULL)) return FALSE;	// 200ms
	s_uart_log.act_send_data = actLogSendData;
	s_uart_log.act_receive_data = actLogReceiveData;

    pifLog_Init();
	// 512, not the 256 the other examples use. There is no log buffer here, so a print goes straight	
	// into this one, and the banner of appSetup() is about 360 bytes - all of it written before the	
	// task loop starts and drains any of it.
	if (!pifLog_AttachUart(&s_uart_log, 512)) return FALSE;												// 512bytes

    if (!pifSoundLevel_Init(&g_sound, PIF_ID_AUTO, SOUND_RATE_HZ, SOUND_WINDOW)) return FALSE;
    if (!pifSoundLevel_SetFullScale(&g_sound, SOUND_FULL_SCALE)) return FALSE;

    // After the instance is set up, so that the first sample finds it ready.
	Timer3.attachInterrupt(_isrSample).start(SAMPLE_PERIOD_US);
	return TRUE;
}
