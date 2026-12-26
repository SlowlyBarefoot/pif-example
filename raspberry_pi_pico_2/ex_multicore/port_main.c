/**
 * 포팅 코드. RP2350과 pico-sdk에 닿는 것은 전부 여기에 있고, 두 코어를 세우는 일도 여기에 있다. 응용은
 * app_main_core0.c와 app_main_core1.c 둘뿐이며, 그 둘은 자기 태스크를 더하는 일만 한다.
 *
 * The port: everything that touches the RP2350 and pico-sdk, and the bringing up of both cores. The
 * application is app_main_core0.c and app_main_core1.c, and those two do nothing but add their tasks.
 */
#include <stdio.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/structs/systick.h"
#include "hardware/sync.h"

#include "app_port.h"
#include "communication/pif_uart.h"
#include "core/pif_log.h"


#ifdef PIF_LOG_COMMAND
	#define PORT_CORE0_TASK_COUNT	4		// _taskReport, the log, and the RX and TX of the console
#else
	#define PORT_CORE0_TASK_COUNT	1		// _taskReport
#endif
#define PORT_CORE0_TIMER_COUNT	1			// The log drains the ring of the other core from a timer (7.2)
#define PORT_CORE1_TASK_COUNT	0

#define CORE_START_TIMEOUT_US	1000000UL	// How long core 0 waits for core 1 to answer


// --------------------------------------------------------------------------------------------------------
// Platform
// --------------------------------------------------------------------------------------------------------

// The 1 us source both cores read (3.1). On RP2350 the timer counts for the chip, not for a core, which is
// what lets a time stamp of core 1 be compared with one of core 0. pif_CoreCheck() refuses a port that gives
// each core a counter of its own.
uint32_t actMicros()
{
	return time_us_32();
}

uint32_t portIrqDisable()
{
	return save_and_disable_interrupts();
}

void portIrqRestore(uint32_t state)
{
	restore_interrupts(state);
}

// A board without a pin of its own for the LED -- the wireless ones carry it on the CYW43 -- simply has
// nothing to light here, and the application is none the wiser.
void portLed(BOOL on)
{
#ifdef PICO_DEFAULT_LED_PIN
	gpio_put(PICO_DEFAULT_LED_PIN, on);
#else
	(void)on;
#endif
}

// 1ms 틱은 두 코어에서 따로 돌고, ISR 통계 목록은 코어마다 따로다(4.3). 그래서 코어마다 자기 PifTaskIsr을
// 하나씩 등록하고, 핸들러는 자기 코어의 것에 적는다 -- 이 예제에서 코어별로 정말 다른 숫자가 나오는 칸이다.
// 이 배열을 하나로 두면 두 코어가 같은 카운터에 적어 둘을 합한 값이 양쪽에 나온다.
//
// The 1 ms tick runs on each core on its own and the ISR statistics list is per core (4.3), so each core
// registers a PifTaskIsr of its own and the handler counts into the one of the core it is taken on -- the
// one column of the report whose two numbers really differ. One shared object instead would have both cores
// counting into it and both rows showing their sum.
static PifTaskIsr s_systick_isr[PIF_CORE_COUNT];

// SysTick lives in the private peripheral block, so each core has one of its own and sets it up for itself
// (3.2). Both cores reach the same handler: the vector table is shared and the interrupt is taken on the
// core whose counter reached zero.
static void _systickInit()
{
	systick_hw->csr = 0;
	systick_hw->rvr = (clock_get_hz(clk_sys) / 1000u) - 1u;
	systick_hw->cvr = 0;
	systick_hw->csr = 0x07;		// ENABLE | TICKINT | CLKSOURCE = processor clock
}

static void _systickBody(void *p_arg)
{
	(void)p_arg;

	pif_sigTimer1ms();
}

// Weak handler of pico-sdk, overridden here. Core 0 advances the time base and core 1 only counts its own
// beat: pif_sigTimer1ms() decides which from PIF_CORE_ID(), so the two cores do not race the clock forward
// at twice the rate (3.2).
//
// 본문을 pifTaskManager_sigInterrupt()에 넘기면 호출 수를 세고 PIF_ISR_SAMPLE분의 1을 재어, 보고의 isr
// 칸이 상수 0이 아니라 이 코어의 틱이 실제로 먹는 몫이 된다. 등록 전에 인터럽트가 먼저 돌아도 괜찮다 --
// pifTaskManager_AddIsr()이 그 전에 센 것을 버린다.
//
// Handing the body to pifTaskManager_sigInterrupt() counts the calls and times one in PIF_ISR_SAMPLE, which
// is what turns the isr column of the report from a constant zero into what this core's tick actually costs
// it. The interrupt running before the handler is registered does no harm: pifTaskManager_AddIsr() drops
// whatever was counted before it.
void isr_systick(void)
{
	pifTaskManager_sigInterrupt(&s_systick_isr[PIF_CORE_ID()], _systickBody, NULL);
}

// 코어마다 자기 스케줄러가 선 다음에 부른다. pifTaskManager_Init()보다 먼저 부르면 목록이 비워진다.
// Called on each core once its scheduler stands. Before pifTaskManager_Init() the list would be cleared.
static BOOL _systickStat()
{
	return pifTaskManager_AddIsr(&s_systick_isr[PIF_CORE_ID()], "SysTick", 0);
}


// --------------------------------------------------------------------------------------------------------
// Log
// --------------------------------------------------------------------------------------------------------

#ifndef PIF_LOG_COMMAND

// stdio of pico-sdk takes the finished line. Without the log buffer this runs where the line is printed, so
// it has to be short; USB CDC drops instead of waiting, which is what a sink is asked to do.
static BOOL _logWrite(PifLogSink *p_sink, PifLogType type, const char *p_prefix, const char *p_text)
{
	(void)p_sink;
	(void)type;

	if (p_prefix) fputs(p_prefix, stdout);
	fputs(p_text, stdout);
	return TRUE;
}

static PifLogSink s_log_sink = {
	.act_write = _logWrite,
	.type_mask = PIF_LOG_TYPE_ALL
};

#endif	// PIF_LOG_COMMAND


// --------------------------------------------------------------------------------------------------------
// Console
// --------------------------------------------------------------------------------------------------------

#ifdef PIF_LOG_COMMAND

#define CONSOLE_BAUDRATE	115200UL	// Nominal: USB CDC runs at its own rate, and pif only times with it
#define CONSOLE_TX_SIZE		512			// The ring pifLog keeps for the terminal
#define CONSOLE_LINE_SIZE	64			// Longest command line
#define CONSOLE_POLL_US		1000		// 1ms

static PifUart s_console;

// stdio of pico-sdk is the terminal: USB CDC while a host is attached, the UART pins otherwise. pif wants a
// PifUart, and these two are the whole adapter -- it needs no buffers of its own, since pifLog keeps both
// the transmit ring and the command line.
static uint16_t _consoleReceive(PifUart *p_uart, uint8_t *p_data, uint16_t size)
{
	uint16_t i;
	int ch;

	(void)p_uart;

	for (i = 0; i < size; i++) {
		ch = getchar_timeout_us(0);
		if (ch < 0) break;
		p_data[i] = (uint8_t)ch;
	}
	return i;
}

static uint16_t _consoleSend(PifUart *p_uart, uint8_t *p_data, uint16_t size)
{
	size_t sent;

	(void)p_uart;

	sent = fwrite(p_data, 1, size, stdout);
	fflush(stdout);
	return (uint16_t)sent;
}

// Both tasks belong to core 0, because the log does (PIF_LOG_CORE). Core 1 reaches the terminal through the
// ring, and never through this UART.
static BOOL _consoleInit()
{
	if (!pifUart_Init(&s_console, PIF_ID_AUTO, CONSOLE_BAUDRATE)) return FALSE;
	s_console.act_receive_data = _consoleReceive;
	s_console.act_send_data = _consoleSend;

	if (!pifUart_AttachRxTask(&s_console, PIF_ID_AUTO, TM_PERIOD, CONSOLE_POLL_US, "ConsoleRx")) return FALSE;
	if (!pifUart_AttachTxTask(&s_console, PIF_ID_AUTO, TM_PERIOD, CONSOLE_POLL_US, "ConsoleTx")) return FALSE;
	return TRUE;
}

#endif	// PIF_LOG_COMMAND

// --------------------------------------------------------------------------------------------------------
// Report
// --------------------------------------------------------------------------------------------------------

// What the cores and the ring between them are doing. It belongs to the port and not to the application:
// placing tasks is a decision a person makes, since nothing balances the cores by itself (6.2), and the
// numbers that decision rests on are about the platform, not about what the product does.
//
// window_end_us comes first because the one second windows of the cores do not line up, and a core that has
// stopped leaves its last numbers in place; peak says whether the ring is the right size and lost whether it
// was already too small (5.7), so a log that drops lines says so instead of going quiet.
//
// 창을 아직 한 번도 닫지 않은 코어는 pifTaskManager_GetCoreStat()이 거절하므로 그 줄이 빠진다. 첫 보고에
// 코어 줄이 하나뿐이라면 그 코어가 아직 1초를 채우지 못한 것이다.
//
// A core that has yet to close a window is refused by pifTaskManager_GetCoreStat() and its line is left out.
// One core line in the first report means that core has not filled its first second.
static uint32_t _taskReport(PifTask *p_task)
{
	PifCoreStat stat;
	uint32_t now;
	int32_t age;
	int core;

	(void)p_task;

	now = actMicros();
	for (core = 0; core < PIF_CORE_COUNT; core++) {
		if (!pifTaskManager_GetCoreStat(core, &stat)) continue;

		// 부호 있는 뺄셈이어야 한다. now를 슬롯보다 먼저 읽으므로, 그 사이에 저쪽 코어가 창을 닫으면
		// window_end_us가 now보다 앞서고, 부호 없이 빼면 그것이 4294967ms로 나온다. 이 예제는 바로 그
		// 경계에 앉아 있다: 두 코어의 창은 각자의 pifTaskManager_Init() 시각에서 시작해 하나뿐인 1us
		// 소스 위를 달리므로 1ms 남짓 어긋난 채로 고정되고, 2초 주기인 이 태스크는 매번 같은 자리에서
		// 읽는다. age가 늘 999ms 근처인 것이 그 간격이다.
		//
		// The subtraction has to be signed. now is read before the slots, so a window the other core closes
		// in between lands ahead of it, and taken unsigned that reads as 4294967ms. This example sits right
		// on that boundary: the windows of the two cores start from their own pifTaskManager_Init() and run
		// on the one 1 us source, so they stay a millisecond or so apart for good, and this task, at 2 s,
		// reads from the same spot every time. An age of about 999 ms is that gap.
		age = (int32_t)(now - stat.v.window_end_us);
		if (age < 0) age = 0;

		pifLog_Printf(LT_INFO, "core%d task=%d%% timer=%d%% isr=%d.%d%% age=%lums",
				core, stat.v.task_load, stat.v.timer_load,
				stat.v.isr_load10 / 10, stat.v.isr_load10 % 10,
				(unsigned long)(age / 1000));
	}

	for (core = 1; core < PIF_CORE_COUNT; core++) {
		pifLog_Printf(LT_INFO, "  ring%d peak=%lu/%d lost=%lu", core,
				(unsigned long)pifLog_RemotePeak(core), PIF_LOG_CORE_RING_SIZE,
				(unsigned long)pifLog_RemoteLost(core));
	}
	return 0;
}


// --------------------------------------------------------------------------------------------------------
// Startup
// --------------------------------------------------------------------------------------------------------

// How this chip starts its other core, which is why it is here. main_core1() of main.c is where that core
// comes up; the application says what runs there, in app_main_core1.c, and says nothing about getting it
// going.
static BOOL _core1Start()
{
	uint32_t start;

	// pif_Init() cleared every slot before it raised pif_state, so a READY left over from an earlier run
	// cannot be read as this one's and the port has nothing to clear here (5.2).
	multicore_launch_core1(main_core1);

	// pif_CoreCheck() catches a core that never started, a number taken twice, an image built against a
	// different contract, and a 1 us source that is not shared. Nothing else would notice the last one
	// until the time stamps of the two cores were already being compared and were already wrong.
	start = actMicros();
	while (!pif_CoreCheck()) {
		if (actMicros() - start > CORE_START_TIMEOUT_US) {
			printf("core 1 did not come up: pif_error %d\n", pif_error);
			return FALSE;
		}
		tight_loop_contents();
	}
	return TRUE;
}

// Runs on core 0 at PST_TIMER, before any task runs: everything of the chip, in the order the rest of it
// needs. Both cores stand by the time it returns, so appSetupCore0() -- which pif_Init() calls next --
// finds the whole machine already up.
BOOL portSetupCore0()
{
	// First, because the sink below writes to it and because a failure further down is reported through it.
	stdio_init_all();

	// pif reaches the chip through these two wherever it has to keep a section short. Wired before the tick
	// is started, so that nothing can be interrupted before pif knows how to stop it being.
	pif_act_irq_disable = portIrqDisable;
	pif_act_irq_restore = portIrqRestore;

	_systickInit();

#ifdef PICO_DEFAULT_LED_PIN
	gpio_init(PICO_DEFAULT_LED_PIN);
	gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif

	if (!pifTaskManager_Init(APP_CORE0_TASK_COUNT + PORT_CORE0_TASK_COUNT, PORT_CORE0_TIMER_COUNT)) return FALSE;
	if (!_systickStat()) return FALSE;

#ifdef PIF_LOG_COMMAND
	// Before the log: pifLog_AttachUart() triggers the TX task, so that task has to be there already.
	if (!_consoleInit()) return FALSE;
#endif

	// pifLog_Init() adds the timer that drains the ring of core 1, so the task manager comes first.
	if (!pifLog_Init()) return FALSE;

#ifdef PIF_LOG_COMMAND
	// UseCommand before AttachUart, so the attach can send the first prompt. The table is the
	// application's (app_cmd.c); what is wired here is only where its characters come from.
	if (!pifLog_UseCommand(CONSOLE_LINE_SIZE, g_app_cmd_table, "\n# ")) return FALSE;
	if (!pifLog_AttachUart(&s_console, CONSOLE_TX_SIZE)) return FALSE;
#else
	if (!pifLog_AddSink(&s_log_sink)) return FALSE;
#endif
	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 2000000, _taskReport, NULL, TRUE)) return FALSE;	// 2s

	return _core1Start();
}

// The same for core 1, run on that core by pif_InitCore(). It is shorter than the one above by everything
// that belongs to the chip as a whole rather than to a core: the pins, the log and its sink are set up once,
// by core 0, and this core only needs its own tick and its own scheduler.
BOOL portSetupCore1()
{
	_systickInit();

	if (!pifTaskManager_Init(APP_CORE1_TASK_COUNT + PORT_CORE1_TASK_COUNT, 0)) return FALSE;
	return _systickStat();
}
