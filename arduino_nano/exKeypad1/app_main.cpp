#include "app_port.h"


PifKeypad g_keypad;

const char c_cKeys[ROWS * COLS] = {
	'1', '4', '7', '*',
	'2', '5', '8', '0',
	'3', '6', '9', '#',
	'A', 'B', 'C', 'D'
};


static void _evtKeypadPressed(PifKeypad *p_keypad, char cChar)
{
	(void)p_keypad;

	pifLog_Printf(LT_INFO, "Keypad:Pressed %c", cChar);
}

static void _evtKeypadReleased(PifKeypad *p_keypad, char cChar, uint32_t unOnTime)
{
	(void)p_keypad;

	pifLog_Printf(LT_INFO, "Keypad:Released %c T:%lu", cChar, unOnTime);
}

static void _evtKeypadLongPressed(PifKeypad *p_keypad, char cChar, uint32_t unOnTime)
{
	(void)p_keypad;

	pifLog_Printf(LT_INFO, "Keypad:LongPressed %c T:%lu", cChar, unOnTime);
}

static void _evtKeypadDoublePressed(PifKeypad *p_keypad, char cChar)
{
	(void)p_keypad;

	pifLog_Printf(LT_INFO, "Keypad:DoublePressed %c", cChar);
}

BOOL appSetup()
{
    if (!pifKeypad_SetKeymap(&g_keypad, ROWS * COLS, c_cKeys)) return FALSE;
	g_keypad.evt_pressed = _evtKeypadPressed;
    g_keypad.evt_released = _evtKeypadReleased;
    g_keypad.evt_long_pressed = _evtKeypadLongPressed;
    g_keypad.evt_double_pressed = _evtKeypadDoublePressed;
    if (!pifKeypad_Start(&g_keypad, NULL)) return FALSE;

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***            exKeypad1             ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Task=%d/%d\n", pifTaskManager_Count(), TASK_SIZE);
    return TRUE;
}
