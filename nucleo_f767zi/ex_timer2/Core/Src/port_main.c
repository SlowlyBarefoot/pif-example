#include "main.h"
#include "app_port.h"


uint32_t actMicros()
{
    return htim5.Instance->CNT;
}

static void evtLedRedToggle(PifContext *p_context)
{
	static BOOL sw = OFF;

	(void)p_context;

	HAL_GPIO_WritePin(GPIOB, LD1_Pin, sw);
	sw ^= 1;
}

static void evtLedYellowToggle(PifContext *p_context)
{
	static BOOL sw = OFF;

	(void)p_context;

	HAL_GPIO_WritePin(GPIOB, LD2_Pin, sw);
	sw ^= 1;
}

BOOL portSetup()
{
	HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);
	HAL_TIM_IC_Start_IT(&htim5, TIM_CHANNEL_1);

	if (!pifTaskManager_Init(TASK_SIZE, 2)) return FALSE;

	if (!pifTimerManager_Init(&g_timer_1ms, PIF_ID_AUTO, 1000, TIMER_1MS_SIZE)) return FALSE;		// 1000us

	if (!pifTimerManager_Init(&g_timer_100us, PIF_ID_AUTO, 100, TIMER_100US_SIZE)) return FALSE;	// 100us

	g_timer_red = pifTimerManager_Add(&g_timer_1ms, TT_REPEAT);
	if (!g_timer_red) return FALSE;
	pifTimer_AttachEvtFinish(g_timer_red, evtLedRedToggle, NULL, FALSE);

	g_timer_yellow = pifTimerManager_Add(&g_timer_100us, TT_REPEAT);
	if (!g_timer_yellow) return FALSE;
	pifTimer_AttachEvtFinish(g_timer_yellow, evtLedYellowToggle, NULL, FALSE);
	return TRUE;
}
