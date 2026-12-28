#include "app_port.h"

#include "interpreter/pif_basic.h"
#include "protocol/pif_xmodem.h"

#include <string.h>


#define CHANGE_UART_NONE			0
#define CHANGE_UART_LOG_TO_XMODEM	1
#define CHANGE_UART_XMODEM_TO_LOG	2


PifLed g_led_l;
PifTimerManager g_timer_1ms;
PifUart g_uart;

static PifTask* s_task;
static PifXmodem s_xmodem;

static int _cmdBasicDownload(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _cmdBasicPrint(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _cmdBasicHex(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _cmdBasicExecute(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

const PifLogCmdEntry c_psCmdTable[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", NULL },
	{ "download", _cmdBasicDownload, "Download Basic Program", NULL },
	{ "print", _cmdBasicPrint, "Print Basic Program", NULL },
	{ "hex", _cmdBasicHex, "Print Hex Code", NULL },
	{ "exec", _cmdBasicExecute, "Run Basic Program", NULL },

	{ NULL, NULL, NULL, NULL }
};

static char s_basic[1024];
static int s_basic_length;
static int s_change_uart = CHANGE_UART_NONE;

static int _basicProcess1(int count, int* p_params);
static int _basicProcess2(int count, int* p_params);

static PifBasicProcess p_process[] = {
		_basicProcess1,
		_basicProcess2,
		NULL,
};


static int _basicProcess1(int count, int* p_params)
{
	pifLog_Printf(LT_INFO, "P1 = %d :", count);
	for (int i = 0; i < count; i++) {
		pifLog_Printf(LT_NONE, " %d", p_params[i]);
	}
	return p_params[0] + 1;
}

static int _basicProcess2(int count, int* p_params)
{
	pifLog_Printf(LT_INFO, "P2 = %d :", count);
	for (int i = 0; i < count; i++) {
		pifLog_Printf(LT_NONE, " %d", p_params[i]);
	}
	return p_params[0] + 2;
}

static int _cmdBasicDownload(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	s_change_uart = CHANGE_UART_LOG_TO_XMODEM;
	pifTask_SetTrigger(s_task, 0);
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdBasicPrint(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	char buf[66], *p_basic;
	int len = s_basic_length;

	(void)p_entry;

	pifLog_Printf(LT_INFO, "Basic Length = %d", len);
	if (len > 0) {
		pifLog_Print(LT_NONE, "\n-----------------------------------------------------\n");
		buf[64] = 0;
		p_basic = s_basic;
		while (len) {
			if (len < 64) {
				pifLog_Print(LT_NONE, p_basic);
				p_basic += len;
				len = 0;
			}
			else {
				strncpy(buf, p_basic, 64);
				pifLog_Print(LT_NONE, buf);
				p_basic += 64;
				len -= 64;
			}
			pif_Delay1ms(10);
		}
		pifLog_Print(LT_NONE, "\n-----------------------------------------------------");
	}
	else {
		pifLog_Print(LT_INFO, "There is no program.");
	}
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdBasicHex(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	char *p_basic;
	int len = s_basic_length, ptr, i;

	(void)p_entry;

	pifLog_Printf(LT_INFO, "Basic Length = %d", len);
	if (len > 0) {
		pifLog_Print(LT_NONE, "\n-----------------------------------------------------\n");
		ptr = 0;
		while (len) {
			p_basic = s_basic + ptr;
			if (len < 16) {
				pifLog_Printf(LT_NONE, "%4X:", ptr);
				for (i = 0; i < len; i++) {
					pifLog_Printf(LT_NONE, " %2X", p_basic[i]);
				}
				ptr += len;
				len = 0;
			}
			else {
				pifLog_Printf(LT_NONE, "%4X: %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X %2X\n", ptr,
						p_basic[0], p_basic[1], p_basic[2], p_basic[3], p_basic[4], p_basic[5], p_basic[6], p_basic[7],
						p_basic[8], p_basic[9], p_basic[10], p_basic[11], p_basic[12], p_basic[13], p_basic[14], p_basic[15]);
				ptr += 16;
				len -= 16;
			}
			pif_Delay1ms(10);
		}
		pifLog_Print(LT_NONE, "\n-----------------------------------------------------");
	}
	else {
		pifLog_Print(LT_INFO, "There is no program.");
	}
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdBasicExecute(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	pifBasic_Execute(s_basic, 32);		// 32 :  Count of opcodes processed at one time
	return PIF_LOG_CMD_NO_ERROR;
}

static void _evtXmodemRxReceive(uint8_t code, PifXmodemPacket* p_packet)
{
	char *p_basic;
	int i;

	if (code == ASCII_SOH) {
		p_basic = s_basic + s_basic_length;
		strncpy(p_basic, (char*)p_packet->p_data, 128);
		s_basic_length += 128;
		p_basic[s_basic_length] = 0;
	}
	else if (code == XTS_EOT) {
		p_basic = s_basic + s_basic_length - 128;
		for (i = 127; i >= 0; i--) {
			if (p_basic[i] != 0x1A) break;
			p_basic[i] = 0;
			s_basic_length--;
		}
	}
}

static void _evtXmodemFinish(uint16_t delay)
{
	s_change_uart = CHANGE_UART_XMODEM_TO_LOG;
	pifTask_SetTrigger(s_task, delay);
}

static uint32_t _taskChangeUart(PifTask* p_task)
{
	(void)p_task;

	switch (s_change_uart) {
	case CHANGE_UART_LOG_TO_XMODEM:
		pifLog_DetachUart();
	    pifXmodem_AttachTransport(&s_xmodem, &g_uart.parent);

	    pifXmodem_ReadyReceive(&s_xmodem);
		s_basic_length = 0;
		s_change_uart = CHANGE_UART_NONE;
		break;

	case CHANGE_UART_XMODEM_TO_LOG:
		pifXmodem_DetachTransport(&s_xmodem);
	    pifLog_AttachUart(&g_uart, 256);			// 256bytes

		s_change_uart = CHANGE_UART_NONE;
		break;
	}
    return 0;
}

static void _evtComplete(PifBasic* p_owner)
{
	char *sym[2] = { "<=", ">" };

	pifLog_Print(LT_INFO, "Complete:");
	pifLog_Printf(LT_NONE, "\n\tProgram Size = %d %s %d", p_owner->_program_size, sym[p_owner->_program_size > PIF_BASIC_PROGRAM], PIF_BASIC_PROGRAM);
	pifLog_Printf(LT_NONE, "\n\tVariable Count = %d %s %d", p_owner->_variable_count, sym[p_owner->_variable_count > PIF_BASIC_VARIABLE], PIF_BASIC_VARIABLE);
	pifLog_Printf(LT_NONE, "\n\tString Count = %d %s %d", p_owner->_string_count, sym[p_owner->_string_count > PIF_BASIC_STRING], PIF_BASIC_STRING);
	pifLog_Printf(LT_NONE, "\n\tStack Count = %d %s %d", p_owner->_stack_count, sym[p_owner->_stack_count > PIF_BASIC_STACK], PIF_BASIC_STACK);
	pifLog_Printf(LT_NONE, "\n\tParsing Time = %ldms", p_owner->_parsing_time);
	pifLog_Printf(LT_NONE, "\n\tProcess Time = %ldms\n", p_owner->_process_time);
}

BOOL appSetup()
{
    if (!pifLog_UseCommand(32, c_psCmdTable, "\nDebug> ")) return FALSE;			// 32bytes

    if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;							// 500ms
    g_led_l._p_task->name = "LedL";
    pifLed_SBlinkOn(&g_led_l, 1 << 0);

    if (!pifXmodem_Init(&s_xmodem, PIF_ID_AUTO, XT_CRC, NULL)) return FALSE;
    s_xmodem._p_task->name = "Xmodem";
    pifXmodem_AttachEvtRx(&s_xmodem, _evtXmodemRxReceive, _evtXmodemFinish);

	pifBasic_Init(p_process, _evtComplete, NULL);

	s_task = pifTaskManager_Add(PIF_ID_AUTO, TM_EXTERNAL, 0, _taskChangeUart, NULL, TRUE);
	if (!s_task) return FALSE;

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***         ex_basic_xmodem          ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d\n", pifTaskManager_Count(), TASK_SIZE, pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
	return TRUE;
}
