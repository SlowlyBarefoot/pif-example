/**
 * RP2350의 두 코어에서 각각 독립된 스케줄러를 돌린다. 코어 0은 LED와 부하 보고를, 코어 1은 작업 태스크를
 * 맡고, 코어 1의 로그는 링을 건너 코어 0이 출력한다. stdio(USB CDC와 UART)로 결과를 볼 수 있다.
 *
 * Runs a scheduler of its own on each core of the RP2350. Core 0 takes the LED and the load report, core 1
 * takes a work task, and the lines core 1 logs cross a ring for core 0 to print. Watch it on stdio
 * (USB CDC and UART).
 *
 * 이 파일에는 칩에 닿는 것이 하나도 없다. 두 코어의 입구가 어떻게 생겼는지만 있고, 그 입구가 RP2350의
 * 것이라는 사실은 app_port.h 너머에 있다.
 *
 * Nothing here touches the chip. This file is the shape of the two entry points and nothing else; that
 * they are the entry points of an RP2350 is on the far side of app_port.h.
 *
 * See docs/specs/pif-multicore.md of the pif-pro repository for the design this follows.
 */
#include <stdio.h>

#include "app_port.h"
#include "core/pif_log.h"


int main()
{
	// 리셋에서 모든 코어가 여기로 드는 칩에서는 이 갈래가 나머지 코어를 제 입구로 보낸다. RP2350처럼
	// 코어 0이 코어 1에 진입점을 건네는 칩에서는 코어 0만 여기 오므로 이 갈래가 한 번도 돌지 않는다.
	// 어느 쪽이든 같은 파일이 쓰이고, 그 차이는 app_port.h 너머에 남는다(5.2).
	//
	// On a chip where every core comes out of reset into main(), this branch sends the rest to their own
	// entry point. On one like the RP2350, where core 0 hands core 1 an entry point, only core 0 ever gets
	// here and the branch never runs. The same file serves both, and which one it is stays on the far side
	// of app_port.h (5.2).
	if (PIF_CORE_ID() != 0) {
		main_core1();
		return 0;
	}

	if (!pif_Init(actMicros, portSetupCore0, appSetupCore0)) {
		printf("pif_Init failed: %d\n", pif_error);
		return 1;
	}

	pifLog_Printf(LT_INFO, "pif multicore on RP2350, %d cores", PIF_CORE_COUNT);
#ifdef PIF_LOG_COMMAND
	pifLog_Print(LT_INFO, "Type help for the commands that show what the two cores are doing.\n");
#endif

	// 터미널의 stop 명령은 요청만 적어 둔다. pif_Exit()은 루프가 걷고 있는 것을 치우므로 태스크 안에서
	// 부를 수 없고, 이처럼 루프 밖에서 불려야 한다(5.3).
	//
	// The stop command of the terminal only writes the request. pif_Exit() clears away what the loop is
	// walking, so it cannot be called from inside a task: it belongs outside the loop, here (5.3).
	while (!appCmdStopRequested()) {
		pifTaskManager_Loop();
	}

	// Every core sees pif_state drop on its next pass, tears its own scheduler down and lowers its slot.
	// This waits for all of them, or gives up after PIF_CORE_STOP_TIMEOUT_US and says so in pif_error.
	pif_Exit();
	printf("stopped, pif_error %d\n", pif_error);

	while (TRUE) {}
	return 0;
}

// 코어 1의 진입점. 포트의 기동이 건네거나, 위 main()의 갈래가 부른다 - 칩이 어느 쪽이든 여기로 온다.
// main()과 하는 일이 같아서 - 자기 코어를 세우고 자기 루프를 돈다 - 두 코어의 입구가 한 파일에 나란히
// 있다. 차이는 pif_Init()이 아니라 pif_InitCore()라는 것뿐이고, 그것은 코어를
// 띄우는 방법만 칩마다 다르기 때문이다(5.2).
//
// Core 1's entry point, reached from the port's launch or from the core branch of main() above, whichever
// shape the chip has. It does what main() does -- bring its own core up, then run its own loop -- which is
// why the two entry points sit side by side. The only difference is pif_InitCore() in place of
// pif_Init(), because the launch is the one part of it that differs from chip to chip (5.2).
void main_core1()
{
	if (pif_InitCore(portSetupCore1, appSetupCore1)) {
		while (TRUE) {
			pifTaskManager_Loop();
		}
	}

	// pif_InitCore() has already torn this core down and lowered its slot, so core 0 is free to report the
	// failure and leave. Returning from here would hand that moment to whatever the port's launch does with
	// an entry function that comes back, so the core is parked where it stands instead.
	while (TRUE) {}
}
