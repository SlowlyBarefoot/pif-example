#include "app_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


PifLed g_led_l;
PifTimerManager g_timer_1ms;
PifUart g_uart_host;
PifTask* p_task = NULL;


static void _evtUartTxFlowState(PifContext *p_context, SWITCH state)
{
	(void)p_context;

	pifLog_Printf(LT_INFO, "Tx Flow State=%d", state);
}

static int _CmdFlowControl(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	const char *name[] = { "None", "", "Software", "Hardware", "Software", "Hardware" };

	(void)p_entry;

	if (argc == 0) {
		pifLog_Printf(LT_NONE, "  Flow Control=%s\n", name[g_uart_host._flow_control]);
		return PIF_LOG_CMD_NO_ERROR;
	}
	else if (argc > 0) {
		if (!strcmp(argv[0], "sw")) {
			pifUart_SetFlowControl(&g_uart_host, UFC_HOST_SOFTWARE, _evtUartTxFlowState);
		}
		else if (!strcmp(argv[0], "hw")) {
			pifUart_SetFlowControl(&g_uart_host, UFC_HOST_HARDWARE, _evtUartTxFlowState);
		}
		else if (!strcmp(argv[0], "no")) {
			pifUart_ResetFlowControl(&g_uart_host);
		}
		else {
			return PIF_LOG_CMD_INVALID_ARG;
		}
		return PIF_LOG_CMD_NO_ERROR;
	}
	return PIF_LOG_CMD_TOO_FEW_ARGS;
}

static int _CmdSendData(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	pifTask_Resume(p_task);
	return PIF_LOG_CMD_NO_ERROR;
}

static void _evtLogControlChar(char ch)
{
	pifLog_Printf(LT_INFO, "Contorl Char = %x", ch);
}

static uint32_t _taskSendMessage(PifTask *p_task)
{
	static char s_message[20];
	static int s_length = 0, s_pos = 0;
	static int s_step = 1;
	int len;

	if (!s_length) {
		pifLog_Printf(LT_INFO, "L:%d", s_step);
		sprintf(s_message, "%d:abcdefghijk\r\n", s_step);
		s_length = strlen(s_message);
		s_pos = 0;
	}
	if (g_uart_host._fc_state) {
		len = pifUart_SendTxData(&g_uart_host, (uint8_t *)s_message + s_pos, s_length - s_pos);
		s_pos += len;
	}
	if (s_pos < s_length) return 1000;		// Not all queued yet: try again in 1ms

	s_length = 0;
	s_step++;
	if (s_step == 100) {
		pifTask_Pause(p_task);
		s_step = 0;
	}
	return 0;
}

#ifdef PIF_USE_COMM_TAP

#define TAP_LAST_SIZE			16

// What the tap of the UART saw for each PifTapDir: TD_RX, TD_TX and TD_RX_LOST.
// Each direction is written from one context only, so the tap needs no lock.
static struct {
	uint32_t count;
	uint8_t last[TAP_LAST_SIZE];		// The last bytes, a ring
	uint8_t pos;
} s_tap[3];

// It may be called from an interrupt, so it only counts and keeps the last bytes.
static void _evtUartTap(PifUart *p_uart, PifTapDir dir, const uint8_t *p_data, uint16_t length)
{
	(void)p_uart;

	s_tap[dir].count += length;
	while (length--) {
		s_tap[dir].last[s_tap[dir].pos] = *p_data++;
		s_tap[dir].pos = (s_tap[dir].pos + 1) % TAP_LAST_SIZE;
	}
}

static int _CmdTap(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	const char *name[] = { "Rx", "Tx", "RxLost" };
	uint32_t i, j, n;

	(void)p_entry;

	if (argc > 0) {
		if (strcmp(argv[0], "clear")) return PIF_LOG_CMD_INVALID_ARG;
		memset(s_tap, 0, sizeof(s_tap));
		return PIF_LOG_CMD_NO_ERROR;
	}
	for (i = 0; i < 3; i++) {
		pifLog_Printf(LT_NONE, "  %s=%lu:", name[i], (unsigned long)s_tap[i].count);
		n = s_tap[i].count < TAP_LAST_SIZE ? s_tap[i].count : TAP_LAST_SIZE;
		for (j = TAP_LAST_SIZE - n; j < TAP_LAST_SIZE; j++) {
			pifLog_Printf(LT_NONE, " %2X", s_tap[i].last[(s_tap[i].pos + j) % TAP_LAST_SIZE]);
		}
		pifLog_Print(LT_NONE, "\n");
	}
	return PIF_LOG_CMD_NO_ERROR;
}

#endif

const PifLogCmdEntry c_cmd_table[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", NULL },
	{ "fc", _CmdFlowControl, "Set and print flow control", "[no | sw | hw]" },
#ifdef PIF_USE_COMM_TAP
	{ "tap", _CmdTap, "Print the tapped bytes, or clear them", "[clear]" },
#endif
	{ "send", _CmdSendData, "Send data", NULL },

	{ NULL, NULL, NULL, NULL }
};

BOOL appSetup()
{
	if (!pifLog_UseCommand(32, c_cmd_table, "\nDebug> ")) return FALSE;		// 32bytes
	pifLog_AttachEvent(_evtLogControlChar);

#ifdef PIF_USE_COMM_TAP
	g_uart_host.evt_tap = _evtUartTap;
#endif

	pifTask_Resume(g_uart_host._p_rx_task);

	if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;					// 500ms
	g_led_l._p_task->name = "LedL";
	pifLed_SBlinkOn(&g_led_l, 1 << 0);

	p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 10000, _taskSendMessage, NULL, FALSE);	// 3ms
	if (!p_task) return FALSE;

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***          ex_uart_fc_host         ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d\n", pifTaskManager_Count(), TASK_SIZE, pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
	return TRUE;
}
