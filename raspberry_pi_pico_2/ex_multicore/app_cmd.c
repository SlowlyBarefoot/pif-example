/**
 * 터미널에서 멀티코어를 확인하는 명령들. 칩에 닿는 것이 한 줄도 없다 -- 포트가 문자를 어디서 받아 오는지는
 * 포트의 일이고, 명령이 무엇인지는 응용의 일이다.
 *
 * 콘솔은 로그 코어 한 곳에서 돈다. 그런데 load와 flood는 "그 코어가" 바빠져야 하는 명령이다. 다른 코어의
 * 태스크는 건드릴 수 없으므로(8.2) 요청을 공유 슬롯에 적고, 그 코어가 자기 폴 태스크에서 집어 간다(5.6).
 * 자기 코어에 대한 요청도 같은 길로 간다. 명령 처리기 안에서 바로 막으면 그 시간이 통계에 잡히지 않기
 * 때문이다 -- pif는 명령을 실행하는 동안 로그 태스크를 pifTask_IgnoreStatistics()로 통계에서 뺀다.
 * 슬롯을 거치면 평범한 태스크 안에서 막히므로 task_load에 그대로 나타난다.
 *
 * The commands that show the multicore behaviour from a terminal. Nothing here touches the chip: where the
 * characters come from is the port's business, what the commands are is the application's.
 *
 * The console runs on one core, the log core. But load and flood have to make *that* core busy. Another
 * core's task may not be touched (8.2), so the request goes into a shared slot and that core picks it up in
 * its own poll task (5.6). A request for the console's own core takes the same road, because blocking
 * inside the command handler would not show up in the figures: while a command runs, pif takes the log task
 * out of the statistics with pifTask_IgnoreStatistics(). Through the slot the block lands in an ordinary
 * task and appears in task_load as it should.
 */
#include <stdlib.h>

#include "app_port.h"


#ifdef PIF_LOG_COMMAND

#define LOAD_MS_MAX			5000	// 더 길면 종료 대기(PIF_CORE_STOP_TIMEOUT_US)와 겹친다
#define FLOOD_LINE_MAX		2000
#define POLL_PERIOD_US		10000	// 10ms. 요청을 늦지 않게 집어 갈 만큼만 자주


// --------------------------------------------------------------------------------------------------------
// 코어 사이의 우편함 / The mailbox between the cores
// --------------------------------------------------------------------------------------------------------

// 자리마다 기록자가 하나다(2.1): req와 그 인자는 콘솔 코어만 쓰고, 상대 코어는 읽기만 한다. 읽은 번호를
// 적어 두는 자리는 그 코어 자신의 것이므로 아무도 건너와 읽지 않는다 -- RP2350처럼 데이터 캐시가 없는
// 칩에서는 그래서 PIF_SHARED가 필요 없다. 캐시가 비일관인 칩의 모델 A라면 이야기가 다르다: 칸마다
// 주인이 하나라도 두 칸이 한 캐시 줄에 앉으므로, 한 코어가 줄을 써 내리며 옆 칸의 값을 되돌린다. 그런
// 칩에서는 이 배열들도 PIF_SHARED에 캐시 줄 간격으로 놓아야 한다.
//
// One writer a location (2.1): the console core writes req and its argument, the other core only reads
// them. Where a core notes the number it has already seen is its own, so nobody reaches across for it --
// which on a chip with no data cache, as the RP2350 has none, is why these need no PIF_SHARED. Under model
// A on a chip whose caches are not coherent it is another matter: one owner a location is not enough once
// two locations sit in one cache line, since a core writing its line back puts its neighbour's value back as
// well. There these arrays belong in PIF_SHARED too, a cache line apart.
typedef union UnAppCmdSlot
{
	struct
	{
		uint32_t load_ms;				///< req보다 먼저 쓰인다 / Written before req
		uint32_t flood_lines;
		volatile uint32_t load_req;		///< 마지막에 올라간다 / Bumped last
		volatile uint32_t flood_req;
		volatile uint32_t print_req;	///< 인자가 없다 / No argument to order against
	} v;
#if PIF_CACHE_LINE > 0
	// 캐시가 있는 칩에서 두 코어의 칸이 한 줄을 나눠 쓰지 않도록. 위 구조체보다 작은 줄을 가진 칩은
	// 이 자리에 그 배수를 적어야 한다.
	uint8_t __line[PIF_CACHE_LINE];
#endif
} AppCmdSlot;

static PIF_SHARED AppCmdSlot s_slot[PIF_CORE_COUNT];

// 각 코어가 자기 칸만 읽고 쓴다.
static uint32_t s_load_seen[PIF_CORE_COUNT];
static uint32_t s_flood_seen[PIF_CORE_COUNT];
static uint32_t s_print_seen[PIF_CORE_COUNT];

// wrong 명령이 "남의 태스크"를 하나 잡으려면 그 손잡이가 있어야 한다. 각 코어가 자기 칸에만 쓰고, 콘솔이
// 그것을 읽는 것은 두 코어가 모두 선 뒤다 -- 그 사이를 갈라 주는 것이 기동 핸드셰이크다(5.2).
static PIF_SHARED PifTask *s_poll_task[PIF_CORE_COUNT];

static volatile BOOL s_stop;
static uint32_t s_base_us;
static uint32_t s_base_ms;


static uint32_t _taskPoll(PifTask *p_task)
{
	uint8_t core = PIF_CORE_ID();
	AppCmdSlot *p_slot = &s_slot[core];
	uint32_t req, arg, start, i;

	(void)p_task;

	req = p_slot->v.load_req;
	if (req != s_load_seen[core]) {
		// 번호를 먼저 읽고 그 다음에 인자를 읽는다. 쓰는 쪽이 반대 순서였기 때문이다(5.6).
		PIF_MEM_BARRIER();
		arg = p_slot->v.load_ms;
		s_load_seen[core] = req;

		pifLog_Printf(LT_INFO, "core%d blocks %lums", core, (unsigned long)arg);
		start = actMicros();
		while (actMicros() - start < arg * 1000UL) {}
	}

	req = p_slot->v.flood_req;
	if (req != s_flood_seen[core]) {
		PIF_MEM_BARRIER();
		arg = p_slot->v.flood_lines;
		s_flood_seen[core] = req;

		for (i = 0; i < arg; i++) {
			pifLog_Printf(LT_INFO, "flood %lu/%lu", (unsigned long)(i + 1), (unsigned long)arg);
		}
	}

	req = p_slot->v.print_req;
	if (req != s_print_seen[core]) {
		// 인자가 없으므로 순서를 맞출 것도 없다. 번호 하나가 곧 요청이다.
		// No argument, so there is nothing to order against: the number alone is the request.
		s_print_seen[core] = req;

		// 자기 목록과 통계를 자기가 찍는다. 줄은 코어별 로그 링을 타고 로그 코어로 건너간다(7.2).
		// It prints its own list and its own figures. The lines cross to the log core through that
		// core's log ring (7.2).
		pifTaskManager_Print();
	}
	return 0;
}


// --------------------------------------------------------------------------------------------------------
// 명령 / The commands
// --------------------------------------------------------------------------------------------------------

static BOOL _coreArg(const char *p_text, long *p_core)
{
	char *p_end;
	long value = strtol(p_text, &p_end, 0);

	if (*p_end || value < 0 || value >= PIF_CORE_COUNT) return FALSE;
	*p_core = value;
	return TRUE;
}

static int _cmdLoad(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	long core, ms;

	(void)p_entry;
	if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_coreArg(argv[0], &core)) return PIF_LOG_CMD_INVALID_ARG;
	ms = strtol(argv[1], NULL, 0);
	if (ms <= 0 || ms > LOAD_MS_MAX) return PIF_LOG_CMD_INVALID_ARG;

	s_slot[core].v.load_ms = (uint32_t)ms;
	// 인자가 자리에 앉은 뒤에 "읽어라"고 말한다. 반대로 하면 상대가 옛 인자를 읽는다(5.6).
	PIF_MEM_BARRIER();
	s_slot[core].v.load_req++;

	pifLog_Printf(LT_NONE, "  core%ld will block %ldms inside a task.\n", core, ms);
	pifLog_Print(LT_NONE, "  Watch the other core keep its period, and its task_load stay put (2.1).\n");
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdFlood(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	long core, lines;

	(void)p_entry;
	if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_coreArg(argv[0], &core)) return PIF_LOG_CMD_INVALID_ARG;
	lines = strtol(argv[1], NULL, 0);
	if (lines <= 0 || lines > FLOOD_LINE_MAX) return PIF_LOG_CMD_INVALID_ARG;

	s_slot[core].v.flood_lines = (uint32_t)lines;
	PIF_MEM_BARRIER();
	s_slot[core].v.flood_req++;

	pifLog_Printf(LT_NONE, "  core%ld will print %ld lines back to back.\n", core, lines);
	if (core != PIF_LOG_CORE) {
		pifLog_Printf(LT_NONE, "  They carry the core in the prefix and arrive in time order (7.2).\n");
		pifLog_Printf(LT_NONE, "  \"load %d <ms>\" first blocks the drain, so the ring overflows and says\n",
				PIF_LOG_CORE);
		pifLog_Print(LT_NONE, "  so with lost, instead of going quiet (5.7).\n");
	}
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdTask(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	long core = PIF_CORE_ID();

	(void)p_entry;
	if (argc > 0 && !_coreArg(argv[0], &core)) return PIF_LOG_CMD_INVALID_ARG;

	if ((uint8_t)core == PIF_CORE_ID()) {
		// 읽기만 하는 명령이라 load와 달리 슬롯을 거칠 이유가 없다. 자기 것은 그 자리에서 찍는다.
		// Unlike load this one only reads, so it has no reason to go through the slot. Its own list
		// is printed where it stands.
		pifTaskManager_Print();
		return PIF_LOG_CMD_NO_ERROR;
	}

#if PIF_CORE_COUNT > 1
	// 상대의 PifTask를 여기서 읽지 않는다. 그 코어가 통계를 갱신하고 풀을 다시 잇는 중이며, 캐시를 가진
	// 칩에서는 묵은 줄이 나오고, 모델 B에서는 주소조차 없다(8.2). 그래서 건너가는 것은 요청 번호 하나뿐이고
	// 목록은 그 코어가 자기 메모리에서 읽어 자기가 찍는다.
	//
	// The other core's PifTask objects are not read here. That core is updating its figures and relinking
	// its pool, a chip with caches would hand back stale lines, and under model B there is no address for
	// them at all (8.2). So all that crosses is one request number, and the list is read and printed by
	// the core that owns it.
	s_slot[core].v.print_req++;

	pifLog_Printf(LT_NONE, "  core%ld will print its own list; the lines arrive with an I%ld prefix.\n",
			core, core);
	pifLog_Printf(LT_NONE, "  Its ring to the log holds %u bytes: lost %lu so far, peak %lu (5.7).\n",
			(unsigned int)PIF_LOG_CORE_RING_SIZE, (unsigned long)pifLog_RemoteLost((uint8_t)core),
			(unsigned long)pifLog_RemotePeak((uint8_t)core));
	pifLog_Print(LT_NONE, "  A long list can overflow it. Run task again and watch lost, not the gaps.\n");
#endif
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdHb(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

#if PIF_CORE_COUNT > 1
	{
		uint32_t now = actMicros();
		int32_t age;
		int core;

		for (core = 0; core < PIF_CORE_COUNT; core++) {
			// 보고 태스크와 같은 이유로 부호 있는 뺄셈이다. 게다가 여기는 저쪽 코어가 슬롯을
			// PIF_CORE_HEARTBEAT_US(1ms)마다 갱신하므로, now를 읽은 뒤 이 줄에 닿기까지의 몇 us가 매번
			// 열려 있다 -- 부호 없이 빼면 그 몇 us가 4294967295us로 나온다.
			//
			// Signed for the reason the report task is, and more so: the other core refreshes its slot every
			// PIF_CORE_HEARTBEAT_US (1 ms), so the few microseconds between reading now and reaching this
			// line are open every time -- and taken unsigned those few read as 4294967295us.
			age = (int32_t)(now - pif_core_hs[core].v.timer1us);
			if (age < 0) age = 0;

			pifLog_Printf(LT_NONE, "  core%d state=%d says=%d sig=%08lX age=%ldus\n", core,
					pif_core_hs[core].v.state, pif_core_hs[core].v.core,
					(unsigned long)pif_core_hs[core].v.signature, (long)age);
		}
		pifLog_Print(LT_NONE, "  age only stays small while that core runs pifTaskManager_Loop() (5.2).\n");
		pifLog_Print(LT_NONE, "  Block a core with load and its age grows while the other's does not.\n");
	}
#else
	pifLog_Print(LT_NONE, "  Single core build: there are no slots.\n");
#endif
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdWrong(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

#if PIF_CORE_COUNT > 1
	{
		uint8_t other = (PIF_CORE_ID() + 1) % PIF_CORE_COUNT;
		PifTask *p_task = s_poll_task[other];

		if (!p_task) {
			pifLog_Printf(LT_NONE, "  core%d has no task to aim at.\n", other);
			return PIF_LOG_CMD_NO_ERROR;
		}

		// 돌려주는 값이 없는 쪽: 거절의 흔적은 pif_error뿐이다.
		pif_ClearError();
		pifTask_Pause(p_task);
		pifLog_Printf(LT_NONE, "  pifTask_Pause(core%d's task) -> pif_error %d%s\n", other, pif_error,
				pif_error == E_WRONG_CORE ? "  = E_WRONG_CORE, refused (8.2)" : "  -- NOT refused!");

		// 돌려주는 값이 있는 쪽: FALSE와 pif_error 둘 다로 말한다.
		pif_ClearError();
		if (pifTask_SetTrigger(p_task, 0)) {
			pifLog_Print(LT_NONE, "  pifTask_SetTrigger() -> TRUE  -- NOT refused!\n");
		}
		else {
			pifLog_Printf(LT_NONE, "  pifTask_SetTrigger() -> FALSE, pif_error %d%s\n", pif_error,
					pif_error == E_WRONG_CORE ? "  = E_WRONG_CORE, refused (8.2)" : "");
		}
		pif_ClearError();
	}
#else
	pifLog_Print(LT_NONE, "  Single core build: every task is this core's.\n");
#endif
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdTime(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	uint32_t us, ms, ref, ratio;

	(void)argc;
	(void)argv;
	(void)p_entry;

	// 한 워드씩이므로 그대로 읽는다. 날짜시각까지 한 묶음으로 보려면 pif_GetDateTime()이다(3.3).
	us = actMicros() - s_base_us;
	ms = pif_cumulative_timer1ms - s_base_ms;
	ref = us / 1000u;
	if (!ref) {
		pifLog_Print(LT_NONE, "  Too early: less than a millisecond since setup.\n");
		return PIF_LOG_CMD_NO_ERROR;
	}

	ratio = (uint32_t)((uint64_t)ms * 100u / ref);
	pifLog_Printf(LT_NONE, "  since setup: 1us source %lums, 1ms time base %lums, ratio %lu.%02lu\n",
			(unsigned long)ref, (unsigned long)ms,
			(unsigned long)(ratio / 100u), (unsigned long)(ratio % 100u));
	pifLog_Printf(LT_NONE, "  1.00 is right. %d.00 would mean every core advances the time base and the\n",
			PIF_CORE_COUNT);
	pifLog_Print(LT_NONE, "  clock runs that many times too fast -- pif_sigTimer1ms() splits it (3.2).\n");
	return PIF_LOG_CMD_NO_ERROR;
}

static int _cmdStop(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

	// 여기서 pif_Exit()을 부르면 루프가 걷고 있는 것을 그 자리에서 치우게 된다. 요청만 적고, 부르는 일은
	// 루프 밖에 있는 main()이 한다(5.3).
	s_stop = TRUE;
	pifLog_Print(LT_NONE, "  stopping: main() leaves its loop and calls pif_Exit() there.\n");
	pifLog_Print(LT_NONE, "  Each core tears its own scheduler down and lowers its slot; core 0 waits\n");
	pifLog_Print(LT_NONE, "  for all of them, or gives up after PIF_CORE_STOP_TIMEOUT_US (5.3).\n");
	return PIF_LOG_CMD_NO_ERROR;
}


const PifLogCmdEntry g_app_cmd_table[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL, NULL },
	{ "task", _cmdTask, "Tasks of a core, that core printing its own (4.5, 8.2)", "[<core>]", NULL },
	{ "load", _cmdLoad, "Block a core inside one of its tasks", "<core> <ms>", NULL },
	{ "flood", _cmdFlood, "Make a core print lines back to back", "<core> <lines>", NULL },
	{ "hb", _cmdHb, "Handshake slot of every core, and how fresh it is", NULL, NULL },
	{ "wrong", _cmdWrong, "Reach for another core's task on purpose", NULL, NULL },
	{ "time", _cmdTime, "The 1 us source against the 1 ms time base", NULL, NULL },
	{ "stop", _cmdStop, "pif_Exit(): the shutdown handshake", NULL, NULL },
	{ NULL, NULL, NULL, NULL, NULL }
};


BOOL appCmdSetup()
{
	uint8_t core = PIF_CORE_ID();
	PifTask *p_task;

	// APP_CMD_TASK_COUNT of app_port.h counts this one, on every core.
	p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, POLL_PERIOD_US, _taskPoll, NULL, TRUE);
	if (!p_task) return FALSE;
	p_task->name = "Cmd";

	s_poll_task[core] = p_task;

	if (core == PIF_LOG_CORE) {
		s_base_us = actMicros();
		s_base_ms = pif_cumulative_timer1ms;
	}
	return TRUE;
}

BOOL appCmdStopRequested()
{
	return s_stop;
}

#else	// PIF_LOG_COMMAND

BOOL appCmdSetup()
{
	return TRUE;
}

BOOL appCmdStopRequested()
{
	return FALSE;
}

#endif	// PIF_LOG_COMMAND
