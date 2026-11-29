#include "main.h"

#include "app_port.h"





static PifUart s_uart_log;



static uint16_t s_usLogTx;

static uint8_t s_ucLogRx;





uint32_t actMicros()

{

    return htim2.Instance->CNT;

}



static BOOL actLogStartTransfer(PifUart* p_uart)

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



static void evtLedToggle(void *pvIssuer)

{

	static BOOL sw = OFF;



	(void)pvIssuer;



    HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, sw);

	sw ^= 1;

}



BOOL portSetup()

{

	HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);



	if (!pifTaskManager_Init(TASK_SIZE, 1)) return FALSE;



	if (!pifTimerManager_Init(&g_timer_1ms, PIF_ID_AUTO, 1000, TIMER_1MS_SIZE)) return FALSE;		// 1000us



	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, huart2.Init.BaudRate)) return FALSE;

	if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;

	if (!pifUart_AttachRxTask(&s_uart_log, PIF_ID_AUTO, TM_PERIOD, 200000, NULL)) return FALSE;		// 200ms

	if (!pifUart_AllocRxBuffer(&s_uart_log, 64)) return FALSE;										// 64bytes

	if (!pifUart_AllocTxBuffer(&s_uart_log, 128)) return FALSE;										// 128bytes

	s_uart_log.act_start_transfer = actLogStartTransfer;



	HAL_UART_Receive_IT(&huart2, &s_ucLogRx, 1);



	/* A command that prints many lines at once fills the transmit buffer faster than the UART empties it, and
	 * it has no chance to empty while the command holds the task. "cat" is the one here: 64 lines of a text
	 * file, each kept as 3 bytes of header and its text, so 4KB carries a file of ordinary line lengths whole.
	 * The lines that do not fit are lost, which is why "cat" reads pifLog_DropCount() and says so. */
	if (!pifLog_InitHeap(4096)) return FALSE;										/* 4096bytes */

	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;											// 256bytes



	g_timer_led = pifTimerManager_Add(&g_timer_1ms, TT_REPEAT);

	if (!g_timer_led) return FALSE;

	pifTimer_AttachEvtFinish(g_timer_led, evtLedToggle, NULL, FALSE);



	return TRUE;

}

