#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_task_manager.h"


// 포트(main.c와 port_main.c)와 응용(app_main_core*.c)의 경계. 포트는 아래 app*만 부르고, 응용 파일은
// port*만 부른다. 어느 쪽도 상대의 안을 들여다보지 않으며, 이 헤더에 없는 이름은 상대에게 없는 것이다.
//
// The boundary between the port (main.c and port_main.c) and the application (app_main_core*.c). The port
// calls only the app* below, an application file calls only the port*, and neither looks inside the other:
// a name that is not here is a name the other side does not have.


// -------- 포트가 응용에게 / What the port offers -----------------------------------------------------

uint32_t actMicros();
uint32_t portIrqDisable();
void portIrqRestore(uint32_t state);
void portLed(BOOL on);
BOOL portSetupCore0();
BOOL portSetupCore1();

// 포트 안에서만 쓰인다: main.c가 정의하고, port_main.c의 코어 1 기동이 건네거나 main()의 코어 갈래가
// 부른다. 응용은 부르지 않는다.
//
// Inside the port only: main.c defines it, and either the core 1 launch of port_main.c passes it on or the
// core branch of main() calls it. The application never does.
void main_core1();


// -------- 응용이 포트에게 / What the application offers ----------------------------------------------

// 코어마다 응용 파일 하나. 포트는 자기가 세우는 코어의 것만 부르고, 그 코어의 스케줄러를 얼마나 크게
// 잡을지는 아래 개수로 안다.
//
// One application file a core. The port calls the one of the core it is bringing up, and sizes that
// core's scheduler from the count beside it.
#ifdef PIF_LOG_COMMAND
	#define APP_CMD_TASK_COUNT	1
#else
	#define APP_CMD_TASK_COUNT	0
#endif

#define APP_CORE0_TASK_COUNT	(1 + APP_CMD_TASK_COUNT)		// app_main_core0.c + app_cmd.c
#define APP_CORE1_TASK_COUNT	(1 + APP_CMD_TASK_COUNT)		// app_main_core1.c + app_cmd.c

BOOL appSetupCore0();
BOOL appSetupCore1();

// app_cmd.c의 명령 표. 포트가 이것을 pifLog_UseCommand()에 건다 -- 문자를 어디서 받아 오는지는 포트의
// 일이고, 명령이 무엇인지는 응용의 일이다.
//
// The command table of app_cmd.c. The port hangs it on pifLog_UseCommand(): where the characters come
// from is the port's business, what the commands are is the application's.
#ifdef PIF_LOG_COMMAND
	extern const PifLogCmdEntry g_app_cmd_table[];
#endif

// main()의 루프가 매 패스 묻는다. stop 명령은 요청만 적고, pif_Exit()은 루프 밖에서 불리어야 한다(5.3).
// Asked by the loop of main() on every pass. The stop command only writes the request; pif_Exit() has to
// be called outside the loop (5.3).
BOOL appCmdStopRequested();


// -------- 응용 파일끼리 / Between the application files -----------------------------------------

// 코어마다 자기 appSetupCore*()에서 한 번 부른다. 코어마다 폴 태스크를 하나 세운다.
// Called once by each core from its own appSetupCore*(). It stands up one poll task a core.
BOOL appCmdSetup();


#endif	// APP_PORT_H
