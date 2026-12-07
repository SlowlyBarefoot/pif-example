#include "main.h"
#include "app_port.h"


static PifUart s_uart_log;

static uint16_t s_usLogTx;
static uint8_t s_ucLogRx;

// The window and the bins of the sliding DFT, which stay with the instance. 256 floats is 1 KB and
// the 72 bins are 1,152 bytes more; nothing of the sound itself is kept beyond that. The band only
// uses as many bins as it needs, so the rest of the buffer costs RAM and no time at all.
float g_tone_samples[TONE_WINDOW];
PifSdftBin g_tone_bins[TONE_BIN_CAPACITY];


uint32_t actMicros()
{
    return htim2.Instance->CNT;
}

static BOOL actLogStartTransfer(PifUart *p_uart)
{
	uint8_t *pucData, ucState;

	s_usLogTx = 0;
	ucState = pifUart_StartGetTxData(p_uart, &pucData, &s_usLogTx);
	if (ucState & PIF_UART_SEND_DATA_STATE_DATA) {
		HAL_UART_Transmit_IT(&huart2, pucData, s_usLogTx);
		return TRUE;
	}
	return FALSE;
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
	uint8_t *pucData, ucState;

	if (huart->Instance == USART2) {
		ucState = pifUart_EndGetTxData(&s_uart_log, s_usLogTx);
		if (!(ucState & PIF_UART_SEND_DATA_STATE_EMPTY)) {
			s_usLogTx = 0;
			ucState = pifUart_StartGetTxData(&s_uart_log, &pucData, &s_usLogTx);
			if (ucState & PIF_UART_SEND_DATA_STATE_DATA) {
				HAL_UART_Transmit_IT(huart, pucData, s_usLogTx);
			}
		}
	}
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
	if (huart->Instance == USART2) {
		pifUart_PutRxByte(&s_uart_log, s_ucLogRx);
		HAL_UART_Receive_IT(huart, &s_ucLogRx, 1);
	}
}

void portToneLed(SWITCH state)
{
	HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, state ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

// The pending bit is cleared as well as the interrupt disabled: an update that was latched a moment
// before the stop would otherwise run once more, into an instance that is being built again.
void portToneSampling(SWITCH state)
{
	if (state) {
		__HAL_TIM_CLEAR_FLAG(&htim3, TIM_FLAG_UPDATE);
		HAL_TIM_Base_Start_IT(&htim3);
	}
	else {
		HAL_TIM_Base_Stop_IT(&htim3);
		__HAL_TIM_CLEAR_FLAG(&htim3, TIM_FLAG_UPDATE);
		HAL_NVIC_ClearPendingIRQ(TIM3_IRQn);
	}
}

// TIM3 counts microseconds over a period of 125, so this runs at the 8 kHz the sampling asks for.
//
// The conversion is not waited for: the one started at the previous tick finished 120 us ago, so the
// reading is taken first and the next conversion is started on the way out. Nothing here can spin.
//
// pifSoundTone_sigSamples() carries the DFT update of every bin of the band, a few hundred cycles
// with the FPU of this part. That is the whole reason the tone detector is on an M4F: the same work
// in software floating point, as a Cortex-M3 would do it, is more than ten times as long.
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
	int16_t sample;

	if (htim->Instance != TIM3) return;

	if (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC)) {
		// Reading the data register is what clears EOC.
		sample = (int16_t)HAL_ADC_GetValue(&hadc1);
		pifSoundTone_sigSamples(&g_tone, &sample, 1);
	}
	HAL_ADC_Start(&hadc1);
}

BOOL portSetup()
{
	HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);

	if (!pifTaskManager_Init(TASK_SIZE, 1)) return FALSE;

	if (!pifTimerManager_Init(&g_timer_1ms, PIF_ID_AUTO, 1000, TIMER_1MS_SIZE)) return FALSE;		// 1000us

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, huart2.Init.BaudRate)) return FALSE;
	if (!pifUart_AttachRxTask(&s_uart_log, PIF_ID_AUTO, TM_PERIOD, 200000, NULL)) return FALSE;		// 200ms
	if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
	if (!pifUart_AllocRxBuffer(&s_uart_log, 256)) return FALSE;										// 256 bytes
	if (!pifUart_AllocTxBuffer(&s_uart_log, 128)) return FALSE;										// 128 bytes
	s_uart_log.act_start_transfer = actLogStartTransfer;

	HAL_UART_Receive_IT(&huart2, &s_ucLogRx, 1);

	if (!pifLog_InitHeap(1024)) return FALSE;														// 1024bytes
	if (!pifLog_AttachUart(&s_uart_log, 128)) return FALSE;											// 128bytes

	if (!pifSoundTone_Init(&g_tone, PIF_ID_AUTO, TONE_RATE_HZ, TONE_WINDOW, g_tone_samples,
			TONE_MIN_HZ, TONE_MAX_HZ, g_tone_bins, TONE_BIN_CAPACITY)) return FALSE;

	// After the instance is set up, so that the first sample finds it ready.
	portToneSampling(ON);
	return TRUE;
}
