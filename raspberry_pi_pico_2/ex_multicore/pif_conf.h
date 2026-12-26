#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

#define PIF_STATIC_INLINE					static inline

//#define PIF_WEAK							__attribute__ ((weak))


// -------- Multicore ----------------------------

// The five the platform owes pif (docs/specs/pif-multicore.md 4.1). They come as one block: leave one of
// them out and the build stops, which is the point. Define none of them and a port stays single core.

// Both cores run this one image and ask at run time which of them they are (model A, 2.2).
#define PIF_CORE_COUNT						2

// CPUID of the SIO block, 0 on core 0 and 1 on core 1. A single load from a register the two cores see
// differently, so no call and no state of our own. pico-sdk spells the same read get_core_num().
#define PIF_CORE_ID()						(*(volatile unsigned int *)0xd0000000u)

// Cortex-M33 data memory barrier. It orders the stores around a ring index; it is not what makes a write
// visible, which on this chip needs nothing because there is no data cache (5.6).
#define PIF_MEM_BARRIER()					__asm volatile ("dmb 0xF" ::: "memory")

// RP2350 has no data cache, so what the two cores share needs no section of its own and no padding.
#define PIF_SHARED
#define PIF_CACHE_LINE						0


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL


// -------- pifLog -------------------------------

// The terminal takes commands. app_cmd.c gives the table, port_main.c says where the characters come
// from, and the commands are what makes the multicore behaviour visible: load, flood, hb, wrong,
// time, stop. Turn it off and the example still runs, printing but not listening.
#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80

// Core 0 owns the log: it holds the USB and UART of stdio, and the other core hands its lines over
// through a ring (7.2). Which core that is belongs to the board, not to pif.
#define PIF_LOG_CORE						0

// 512로도 평소에는 남지만, "task 1"이 코어 1의 목록을 통째로 보내면 태스크마다 한 줄이라 넘칠 수 있다.
// 넘치면 조용히 사라지지 않고 pifLog_RemoteLost()가 센다(5.7).
//
// 512 is room enough in normal running, but "task 1" sends core 1's whole list, a line a task, and that
// can overflow it. An overflow is not silent: pifLog_RemoteLost() counts what was dropped (5.7).
#define PIF_LOG_CORE_RING_SIZE				1024


// -------- pifTask ------------------------------

// The report task of core 0 prints what this collects, for both cores (6.2).
#define PIF_USE_TASK_STATISTICS

// 인터럽트의 몫도 코어마다 따로 모인다. 이 예제에서 두 코어가 똑같이 돌리는 유일한 인터럽트가 1ms
// systick이고, port_main.c가 그것을 코어마다 하나씩 등록한다. 이것이 없으면 보고의 isr 칸은 아무도 쓰지
// 않는 값을 찍는, 늘 0.0%인 칸이 된다.
//
// PIF_ISR_TICKS를 따로 주지 않았으므로 인터럽트 안에서도 1us 소스(time_us_32)를 읽는다. 2~3us짜리 틱을
// 1us 눈금으로 재는 셈이라 평균은 거칠지만, 호출 수는 정확하고 코어마다 다르다는 것이 보이기에는 넉넉하다.
//
// The interrupt share is collected per core as well. The one interrupt both cores run alike in this example
// is the 1 ms systick, and port_main.c registers one of those a core. Without this the isr column of the
// report is a column nothing writes, reading 0.0% for good.
//
// PIF_ISR_TICKS is not given, so the 1 us source (time_us_32) is read inside the interrupt too: a tick of
// two or three microseconds measured on a one microsecond scale. The average is coarse at that, while the
// count is exact, and it is plenty to see that the two cores differ.
#define PIF_USE_ISR_STATISTICS


// -------- pifTimer -----------------------------

//#define PIF_PWM_MAX_DUTY					1000


#endif  // PIF_CONF_H
