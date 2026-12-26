/**
 * 코어 1의 응용. 코어 0의 것과 생김새가 같다는 점이 이 예제가 보이려는 것이다.
 *
 * 이 파일의 pifLog_Printf()는 코어 1에서 불리므로 줄을 링에 넣고 돌아오고, 코어 0이 시각 순으로
 * 출력한다(7.2). 그러나 여기에는 그런 말이 한 줄도 없다 — 코어를 옮겨도 코드가 바뀌지 않는다는 것이
 * 설계의 주장이고, 그 주장이 사실이라면 이 파일은 이렇게 생겨야 한다.
 *
 * The application of core 1, which looks like the one of core 0 -- that likeness is the point.
 *
 * pifLog_Printf() below is called on core 1, so it puts the line into a ring and returns, and core 0
 * prints it in the order the time stamps give (7.2). Nothing here says so. The design claims a module
 * moved to another core keeps calling the same functions, and if that claim holds, this is what the
 * file has to look like.
 */
#include "app_port.h"
#include "core/pif_log.h"


static uint32_t _taskWork(PifTask *p_task)
{
	static uint16_t count = 0;

	(void)p_task;

	pifLog_Printf(LT_INFO, "work %d at %luus", ++count, (unsigned long)pif_timer1us);
	return 0;
}

BOOL appSetupCore1()
{
	// APP_CORE1_TASK_COUNT of app_port.h counts what is added here.
	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 500000, _taskWork, NULL, TRUE)) return FALSE;	// 500ms

	// 터미널의 load·flood 요청을 이 코어가 집어 가게 한다. 그 속을 이 파일은 모른다.
	// Lets this core pick up the load and flood requests of the terminal. This file knows no more.
	if (!appCmdSetup()) return FALSE;
	return TRUE;
}
