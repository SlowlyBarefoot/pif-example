/**
 * 코어 0의 응용. 칩에 닿는 것도, 멀티코어에 관한 것도 한 줄 없다 — 이 파일이 코어 0의 것인 이유는 파일
 * 이름과 포트가 이것을 코어 0에서 부른다는 사실뿐이다. 그대로 app_main_core1.c에 옮겨도 동작한다.
 *
 * The application of core 0. Nothing here touches the chip, and nothing here is about there being more
 * than one core: this file belongs to core 0 because of its name and because the port calls it there.
 * Moved into app_main_core1.c as it stands, it would run.
 */
#include "app_port.h"


static uint32_t _taskLed(PifTask *p_task)
{
	static BOOL sw = FALSE;

	(void)p_task;

	portLed(sw);
	sw ^= 1;
	return 0;
}

BOOL appSetupCore0()
{
	// APP_CORE0_TASK_COUNT of app_port.h counts what is added here.
	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 250000, _taskLed, NULL, TRUE)) return FALSE;	// 250ms

	// 터미널의 load·flood 요청을 이 코어가 집어 가게 한다. 그 속을 이 파일은 모른다.
	// Lets this core pick up the load and flood requests of the terminal. This file knows no more.
	if (!appCmdSetup()) return FALSE;
	return TRUE;
}
