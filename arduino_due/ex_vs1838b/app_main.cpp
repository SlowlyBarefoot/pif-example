#include "app_port.h"


PifVs1838b g_vs1838b;


// Holding a key down sends a repeat frame every 110ms, so a key pressed once gives one Pressed, as many
// Repeated as it was held for, and one Released about 150ms after the last frame.
static void _evtVs1838bPressed(PifVs1838b *p_owner, PifVs1838bFrame *p_frame)
{
	(void)p_owner;

	pifLog_Printf(LT_INFO, "IR:Pressed %s A:%4X C:%2X Raw:%8lX",
			p_frame->protocol == VSP_NEC ? "NEC" : "NEC_EXT", (unsigned)p_frame->address,
			(unsigned)p_frame->command, (unsigned long)p_frame->raw);
}

static void _evtVs1838bRepeated(PifVs1838b *p_owner, PifVs1838bFrame *p_frame, uint16_t count)
{
	(void)p_owner;

	pifLog_Printf(LT_INFO, "IR:Repeated C:%2X N:%u", (unsigned)p_frame->command, count);
}

static void _evtVs1838bReleased(PifVs1838b *p_owner, PifVs1838bFrame *p_frame, uint16_t count)
{
	(void)p_owner;

	pifLog_Printf(LT_INFO, "IR:Released C:%2X N:%u", (unsigned)p_frame->command, count);
}

BOOL appSetup()
{
	g_vs1838b.evt_pressed = _evtVs1838bPressed;
	g_vs1838b.evt_repeated = _evtVs1838bRepeated;
	g_vs1838b.evt_released = _evtVs1838bReleased;

	// The commands of one remote are read off the log. Once they are known, pifVs1838b_SetAddress() keeps
	// the frames of any other remote in the room out of the events.
	// pifVs1838b_SetAddress(&g_vs1838b, 0x0000);

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***            ex_vs1838b            ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Task=%d/%d\n", pifTaskManager_Count(), TASK_SIZE);
	return TRUE;
}
