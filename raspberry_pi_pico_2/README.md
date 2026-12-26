# Raspberry Pi Pico 2 (RP2350)

RP2350의 두 코어에 각각 독립된 스케줄러를 두는 예제이다. 설계는 `pif-pro/docs/specs/pif-multicore.md`를
따른다.

RP2350은 같은 코어 두 개에 이미지 하나를 올리는 **모델 A**이다. 코어 번호는 컴파일 시점이 아니라 실행
중에 `SIO`의 `CPUID`를 읽어서 안다.

---

An example that gives each core of the RP2350 a scheduler of its own. It follows the design in
`pif-pro/docs/specs/pif-multicore.md`.

The RP2350 is **model A**: one image on two identical cores, each asking at run time which of them it is,
by reading `CPUID` of the `SIO` block.

## 무엇이 도는가 / What runs

| | 코어 0 | 코어 1 |
|---|---|---|
| 응용 태스크 | LED 깜박임(250ms), 명령 폴(10ms) | 작업(500ms), 명령 폴(10ms) |
| 포트 태스크 | 부하 보고(2s), 로그, 콘솔 UART의 RX와 TX | 없음 |
| 소유 | 로그 출력단, 콘솔, 시간축 전진 | 없음 |
| 타이머 콜백 | 코어 1의 로그 링 비우기 | 없음 |

생존 신호는 태스크가 아니다. `pifTaskManager_Loop()`이 `PIF_CORE_HEARTBEAT_US`마다 스스로 올린다.

출력은 **USB CDC와 UART 양쪽**으로 나간다. UART는 GP0(TX)·GP1(RX)에 115200 8N1이고, 듣는 사람이
없어도 그대로 송신된다. USB CDC는 호스트가 열거해 주어야 나가므로 부팅 직후 줄은 못 볼 수 있다.


```
00.000 T 00/01/01 00:00
00.000 I0 pif multicore on RP2350, 2 cores
00.500 I1 work 1 at 506703us
01.000 I1 work 2 at 1006705us
02.000 I0 core0 task=0% timer=0% isr=0.2% age=0ms
02.000 I0 core1 task=0% timer=0% isr=0.1% age=999ms
02.000 I0   ring1 peak=56/1024 lost=0
```

`T`로 시작하는 줄은 1분에 한 번 나오는 날짜 줄이다. 그 외의 줄은 타입 문자 뒤의 숫자가 그 줄을 **만든**
코어이다. 코어 1의 줄도 자기 시각을 달고 오므로 한 타임라인에 시각 순으로 섞인다.

이 세 줄은 조용할 때의 숫자다. 읽는 법이 몇 가지 있다.

- **`task=0%`가 맞다.** 250 ms LED 한 번과 500 ms 한 줄은 정수 퍼센트로 0이다. 숫자가 움직이는 것을
  보려면 `load`를 쳐야 한다. `timer`도 코어 1에는 타이머 콜백이 없으니 구조적으로 0이다.
- **`isr`은 코어마다 따로 센다. 그러나 이 눈금으로는 둘을 비교할 수 없다.** 1 ms SysTick이 두 코어가
  똑같이 돌리는 유일한 인터럽트이고, `port_main.c`가 코어마다 `PifTaskIsr`을 하나씩 등록한다(4.3).
  그런데 인터럽트 안에서 읽는 것도 1 µs 소스라, 수백 ns짜리 핸들러의 한 번 측정은 **0 아니면 1 µs다.**
  1 kHz에서 `load10`은 "평균 측정값(µs)"과 같은 값이 되므로, 이 칸이 가질 수 있는 최소 눈금 0.1%가
  **평균 1 µs**에 해당한다. 즉 `0.0%`와 `0.1%`의 차이는 눈금 하나이고, 어느 코어가 더 비싼지를 말해
  주지 않는다 — 틱 자체는 시간축까지 미는 코어 0 쪽이 분명히 더 무겁다. 핸들러 하나를 제대로 재려면
  `pif_conf.h`에 `PIF_ISR_TICKS`로 사이클 카운터를 주어야 한다. 지금 이 칸이 말해 주는 것은
  **"양쪽 다 1 µs 안팎, 1 kHz니까 0.1% 안팎"** 까지다.
- **`age=999ms`가 정상이다.** 두 코어의 1초 창은 각자의 `pifTaskManager_Init()` 시각에서 시작해 하나뿐인
  1 µs 소스 위를 달리므로 **1 ms 남짓 어긋난 채로 고정된다.** 2초 주기인 보고 태스크는 매번 같은 자리에서
  읽게 되어, 코어 1 줄은 늘 **한 창 묵은 숫자**다. 코어 1에 부하를 걸면 다음 보고가 아니라 그다음 보고에
  나타날 수 있다. 그것을 말해 주라고 있는 칸이 `age`다 (6.2).
- **`at ...us`는 500 ms 격자에 앉지 않는다.** 500002, 500001… 주기마다 1 µs 남짓 밀린다. `TM_PERIOD`는
  다음 기한을 **실제로 실행된 시각**에서 다시 세므로 지각이 쌓이지 않는 대신 격자도 지키지 않는다.
  격자를 지키는 것은 `TM_REALTIME`뿐이다. 접두의 시각과 6 ms쯤 차이 나는 것은 `time_us_32()`가 리셋부터,
  SysTick은 `portSetupCore0()`부터 세기 때문이고, 그 차이는 일정하다.

## 빌드 / Building

예제마다 독립된 pico-sdk 프로젝트이다. VS Code에서 **Raspberry Pi Pico 확장**으로 `ex_multicore` 폴더를
열면 SDK와 toolchain을 확장이 잡아 준다. 명령줄로는:

```sh
cd ex_multicore
cmake -G Ninja -B build -S .
cmake -G Ninja -B build -S .     # 한 번 더: 아래 참고
cmake --build build
```

`build/ex_multicore.uf2`가 나온다. BOOTSEL을 누른 채 꽂아 드라이브에 복사하면 된다.

- **cmake를 두 번 부르는 이유** — pico-sdk가 `PICO_PLATFORM`을 `rp2350`에서 `rp2350-arm-s`로 확정하면서
  캐시를 지운다. 첫 번째 호출에서 generator 설정이 함께 날아가므로 한 번 더 돌려야 한다.
- 확장을 쓰지 않으면 `PICO_SDK_PATH`를 환경 변수로 지정한다.
- `pif`는 `pif-example` 옆에 있다고 보고 찾는다. 다른 곳에 있으면 `-DPIF_DIR=`로 알려 준다.
- 무선이 없는 Pico 2라면 `CMakeLists.txt`의 `PICO_BOARD`를 `pico2`로 바꾼다. W는 LED가 핀이 아니라
  CYW43에 달려 있어 `portLed()`가 켤 것이 없다.

## 구조 / The structure

응용과 포팅을 가른 것이 이 예제의 요점이다. **칩에 닿는 파일은 하나뿐이고**, 나머지는 다른 칩으로
그대로 간다.

### 파일 / The files

| 파일 | | 줄 |
|---|---|---|
| `app_main_core0.c` | **응용** — 코어 0의 태스크 | 32 |
| `app_main_core1.c` | **응용** — 코어 1의 태스크 | 38 |
| `app_cmd.c` | **응용** — 터미널 명령. 칩 의존 0 | 372 |
| `main.c` | 두 코어의 진입점. `main()`과 `main_core1()` | 87 |
| `port_main.c` | **포팅** — RP2350과 pico-sdk에 닿는 것 전부, 코어 1 기동, 콘솔 UART | 286 |
| `app_port.h` | 그 둘의 경계 | 75 |
| `pif_conf.h` | 4.1절의 훅 다섯과 모듈 설정 | 72 |

경계를 한 줄로 적으면 이렇다 — **응용 파일은 `port*`만 부르고, 포트는 `app*`만 부른다.** `app_port.h`에
없는 이름은 상대에게 없는 것이다.

두 코어의 진입점은 `main.c`에 나란히 있다. 하는 일이 같기 때문이다 — 자기 코어를 세우고 자기 루프를
돈다. `pif_Init()`과 `pif_InitCore()`로 갈리는 것은 **코어를 띄우는 방법만 칩마다 다르기** 때문이고,
그 한 가지가 `port_main.c`에 남아 있다.

**칩에 닿는 파일은 `port_main.c` 하나뿐이다.** `main.c`에도, 세 응용 파일에도 `#include "pico/..."`가
없다 — 칩을 깨우는 일은 전부 `portSetupCore0()`이 맡는다. 넷 다 pif 헤더만 주고 컴파일하면 그대로
통과하는 것이 그 증거이고, `port_main.c`와 `pif_conf.h`만 다시 쓰면 이 예제는 다른 칩으로 간다.

### 태스크 파일에 없는 것

`app_main_core0.c`와 `app_main_core1.c`에는 **다음이 한 줄도 없다.**

| 없는 것 | 어디로 갔나 |
|---|---|
| `#include "pico/..."`, `gpio_*`, `systick` | 포트. LED조차 `portLed()`를 거친다 |
| `multicore_launch_core1()`, `pif_CoreCheck()` | 포트의 `_core1Start()` |
| `pif_CoreReady()` 생존 신호 태스크 | **pif** — `pifTaskManager_Loop()`이 `PIF_CORE_HEARTBEAT_US`마다 한다 |
| `PIF_CORE_COUNT`, `PifCoreStat`, `pifLog_Remote*` | 포트의 `_taskReport()` |
| 코어 1의 대기 루프와 실패 처리 | **pif** — `pif_InitCore()` |

남은 것은 태스크 본문과 `pifTaskManager_Add()` 한 줄씩이다. `app_main_core1.c`의 `pifLog_Printf()`는
링을 건너 코어 0이 출력하지만(7.2) **그 파일은 그 사실을 모른다.** 두 파일을 맞바꿔도 그대로 돈다 —
"코어를 옮겨도 코드가 바뀌지 않는다"는 설계의 주장이 이 예제에서 눈으로 확인되는 자리다.

셋째 응용 파일 `app_cmd.c`는 다르다. **멀티코어를 들여다보는 것이 그 파일의 일이므로** `PIF_CORE_ID()`,
`PIF_SHARED`, `pif_core_hs`를 스무 번 넘게 쓴다. 그래도 칩에는 닿지 않아, 다른 칩으로 그대로 간다.

### 기동 순서

```
main()      pif_Init(actMicros, portSetupCore0, appSetupCore0)
              pif_CoreBegin()    슬롯을 비운다 - pif_state가 오르기 전에
            pif_state = PST_TIMER
              portSetupCore0()   코어 0: stdio, IRQ 훅, 틱, 핀, 스케줄러, 로그, 보고 태스크
                _core1Start()      multicore_launch_core1(main_core1)
                                   -> pif_CoreCheck 대기
                                                       |
                                   main_core1()  pif_InitCore(portSetupCore1, appSetupCore1)
                                                   portSetupCore1()   틱, 스케줄러
                                                   appSetupCore1()    작업 태스크
                                                   pif_CoreReady() 후 PST_RUNNING 대기
              appSetupCore0()    코어 0: LED 태스크
            pif_state = PST_RUNNING
```

**둘째 코어는 `portSetupCore0()`이 끝나기 전에 이미 서 있다.** 응용이 기동에 관여하지 않으므로 그래도
되고, 그 덕에 `appSetupCore0()`은 기계가 다 선 뒤에 불린다.

기동이 실패하면 `pif_InitCore()`가 `FALSE`를 주고, 그 코어는 자기 스케줄러를 내린 뒤 그 자리에
선다 — 진입 함수에서 돌아가지 않는다. 보고하고 빠져나오는 것은 코어 0의 몫이다.

### 다른 칩으로 옮길 때

위 그림은 **코어 0이 코어 1에 진입점을 건네는** 칩의 것이다. 모델 A가 다 그렇지는 않다 — 설계서 5.2장이
기동 모양 넷을 적고 있고, RP2350은 그중 첫째다.

| 모양 | 누가 코어 1을 깨우나 | 이 예제에서 |
|---|---|---|
| ① 진입점 전달 | 코어 0이 런타임에 함수를 건넨다 | `multicore_launch_core1()` |
| ② 리셋 동시 진입 | 모든 코어가 리셋에서 `main()`에 든다 | `main.c`의 첫 갈래가 받는다 |
| ③ 홀드·릴리스 | 코어 1이 공유 플래그에서 풀린다 | 같음 |
| ④ RTOS 스레드 | 코어에 고정한 스레드마다 루프 | 진입부만 다시 쓴다 |

②③을 받는 것이 `main.c`의 첫 갈래다.

```c
if (PIF_CORE_ID() != 0) {
	main_core1();
	return 0;
}
```

RP2350에서는 코어 0만 `main()`에 오므로 이 갈래가 한 번도 돌지 않는다. 두 모양 모두 `pif_InitCore()`가
`pif_state`가 오를 때까지 기다리므로, 리셋 직후에 들어온 코어도 시간원이 서기 전에 아무것도 건드리지
않는다. **옮길 때 다시 쓰는 것은 `port_main.c`와 `pif_conf.h` 둘뿐이고, `main.c`와 응용 파일은 그대로
간다.**

코어가 셋 이상이면 `main_core1`·`portSetupCore1`·`appSetupCore1`처럼 이름에 박힌 숫자를 코어별 배열로
바꾸는 편이 낫다. 코어 둘에는 지금 모양이 더 읽기 쉽다.

## 터미널 / The terminal

USB CDC나 UART에 터미널을 붙이면 명령을 받는다. `help`를 치면 목록이 나온다.

정상 상태만 보아서는 설계의 주장이 보이지 않는다. 주장이 대부분 "**무언가 잘못돼도** 이렇게 된다"는
형태이기 때문이다. 그래서 명령이 둘로 나뉜다 — 들여다보는 것과, 일부러 망가뜨리는 것.

**들여다보는 명령**

| 명령 | 무엇을 보이는가 | 설계서 |
|---|---|---|
| `task [<코어>]` | 그 코어의 태스크 목록. **그 코어가 자기 것을 찍는다** | 4.5 · 8.2 |
| `hb` | 코어마다의 핸드셰이크 슬롯과 그 **나이** | 5.2 |
| `time` | 1 µs 시간원과 1 ms 시간축의 비율. **1.00이어야 한다** | 3.1 · 3.2 |

**망가뜨리는 명령**

| 명령 | 무엇을 보이는가 | 설계서 |
|---|---|---|
| `load <코어> <ms>` | 그 코어를 태스크 안에서 묶는다. **다른 코어는 주기도 부하도 그대로다** | 2.1 |
| `flood <코어> <줄수>` | 그 코어가 줄을 몰아서 찍는다. 접두의 코어 숫자, 시각 순 병합, `peak` 상승 | 7.2 |
| `wrong` | 남의 코어 태스크에 일부러 손을 댄다 → `E_WRONG_CORE` | 8.2 |
| `stop` | `pif_Exit()`의 종료 핸드셰이크 | 5.3 |

`help`, `version`, `date`, `status`, `log`은 pif 내장이라 딸려 온다.

### 두 가지 시나리오

**① 스케줄러가 서로를 모른다는 것**

```
# load 1 2000
  core1 will block 2000ms inside a task.
  Watch the other core keep its period, and its task_load stay put (2.1).
# hb
  core0 state=1 says=0 sig=00010002 age=287us
  core1 state=1 says=1 sig=00010002 age=611904us      <- 멈춰 있다
```

`age`는 그 코어가 `pifTaskManager_Loop()`을 마지막으로 돈 때로부터의 시간이다. 코어 1이 묶여 있는
동안만 자란다. 그 2초간 LED는 250 ms 그대로 깜박이고, 2초 보고의 `core0` 줄도 평소와 같다 —
단일 코어였다면 아무것도 돌지 않았을 자리다.

**② 넘쳐도 조용히 잃지 않는다는 것**

```
# flood 1 2000
  core1 will print 2000 lines back to back.
...
02.001 I0   ring1 peak=1024/1024 lost=1683
```

코어 1은 줄을 만들기만 하고, 코어 0은 그것을 받아 포맷하고 USB로 내보낸다. 만드는 쪽이 훨씬 빠르니
링은 곧 찬다. **그런데 로그가 조용해지는 것이 아니라 몇 줄을 잃었는지 말한다**(5.7 ③).

`load 0 500`을 먼저 치면 드레인을 맡은 코어까지 막혀 확실히 넘친다.

### 명령이 코어를 건너가는 방법

콘솔은 로그 코어 한 곳에서 돈다. 그런데 `load 1`은 **코어 1이** 바빠져야 하는 명령이다. 다른 코어의
태스크는 건드릴 수 없으므로(8.2) 요청을 공유 슬롯에 적고, 코어 1이 자기 폴 태스크에서 집어 간다.

```
콘솔(코어 0)                       폴 태스크(코어 1)
  slot.load_ms = 2000
  PIF_MEM_BARRIER()                  req != seen ?
  slot.load_req++        ------->    PIF_MEM_BARRIER()
                                     load_ms를 읽는다
```

인자를 먼저 앉히고 번호를 나중에 올린다. 읽는 쪽은 반대로 번호를 먼저 읽고 인자를 나중에 읽는다(5.6).
자리마다 기록자가 하나다 — `req`와 인자는 콘솔 코어만 쓴다.

**자기 코어에 대한 요청도 같은 길을 간다.** 명령 처리기 안에서 바로 막으면 그 시간이 통계에 잡히지
않기 때문이다. pif는 명령이 도는 동안 로그 태스크를 `pifTask_IgnoreStatistics()`로 통계에서 뺀다.

`task <코어>`도 같은 우편함을 쓴다. 다만 **인자가 없다** — 번호 하나가 곧 요청이고, 맞출 순서가 없으니
배리어도 없다. 그리고 읽기만 하는 명령이라 통계를 왜곡할 일이 없으므로 **자기 코어 것은 그 자리에서**
찍는다.

### `task`가 상대의 목록을 읽지 않는 이유

`pifTaskManager_Print()`에 코어 번호를 받게 하는 편이 간단해 보이지만, 그러면 **RP2350에서만** 돈다.

| | |
|---|---|
| 모델 B | `s_sched[]`는 이미지마다의 static이다. 상대 태스크는 **주소가 없다** |
| 캐시 | 설계서 4.2장이 스케줄러를 `PIF_SHARED` **밖에** 두었다. M7이 M4의 것을 읽으면 묵은 캐시 라인이 나온다 |
| 경합 | 소유 코어가 풀을 다시 잇는 중이다. `pifObjArray_Next()`가 그 링크를 따라간다 |
| 찢어짐 | 통계 버킷 둘이 교대하고 카운트가 따로 움직인다. 한 워드가 아니라 5.6장이 구해 주지 못한다 |

그래서 건너가는 것은 **요청 번호 하나**뿐이고, 목록은 그 코어가 자기 메모리에서 읽어 자기가 찍는다.
줄은 7.2장의 코어별 로그 링을 타고 `I1` 접두를 달고 돌아온다.

```
# task 1
  core1 will print its own list; the lines arrive with an I1 prefix.
  Its ring to the log holds 1024 bytes: lost 0 so far, peak 148 (5.7).
...
03.120 I1 Task count: 2, Load: 1%, ISR: 0.2% 1000/s M=3us (us)
03.120 I1   ID Name       M Pa     Period    Blk   PrcM  PrcA ...
03.121 I1    2 Work       P  0       1000      4      3     2 ...
03.121 I1    3 Cmd        P  0      10000      2      1     1 ...
```

목록이 길면 링이 넘칠 수 있다. 그때도 조용해지지 않고 `lost`가 올라간다 — 한 번 더 쳐서 그 숫자를
보면 된다. 예제가 링을 1024로 잡은 이유가 이것이다.

### 터미널이 필요 없다면

`pif_conf.h`의 `PIF_LOG_COMMAND`를 주석 처리하면 콘솔이 통째로 빠지고, 로그는 stdio 싱크로 나간다.
`app_cmd.c`는 빈 함수 두 개만 남는다.

## 설계의 어느 부분이 여기서 보이는가

| 설계서 | 이 예제에서 |
|---|---|
| 2.2 모델 A | 이미지 하나, `PIF_CORE_ID()`가 `CPUID`를 읽는다 |
| 3.1 공유 1 µs | `time_us_32()` — 칩에 하나뿐인 타이머. 코어마다 따로 두면 `pif_CoreCheck()`가 막는다 |
| 3.2 코어별 1 ms | SysTick은 코어마다 따로 있고 각자 설정한다. 시간축은 코어 0만 전진시킨다 |
| 4.3 코어별 통계 | ISR 통계 목록도 코어별이라 SysTick을 코어마다 `PifTaskIsr`로 등록한다 |
| 4.1 다섯 훅 | `pif_conf.h` 맨 위. 한 덩어리라 하나를 빠뜨리면 빌드가 멈춘다 |
| 5.2 기동 핸드셰이크 | `pif_Init()`의 `pif_CoreBegin()` → `multicore_launch_core1()` → `pif_CoreCheck()` |
| 5.3 종료 | `stop` 명령. `pif_Exit()`은 루프 밖에서 불리고, 상대 코어가 내려올 때까지 기다린다 |
| 5.6 슬롯 | 콘솔의 `load`·`flood`·`task` 요청이 코어를 건너가는 길. `app_cmd.c` |
| 6.2 코어 간 통계 | `pifTaskManager_GetCoreStat()`. `age`를 먼저 보아야 하고, 그 뺄셈은 부호 있는 것이어야 한다 |
| 7.2 pifLog | 코어 1의 `pifLog_Printf()`는 링에 넣고 돌아오며, 코어 0이 시각 순으로 출력한다 |
| 8.2 소유권 | `wrong` 명령. `pifTask_Pause()`는 `pif_error`로, `SetTrigger()`는 `FALSE`로 거절한다 |

## 포팅할 때 걸리는 곳

- **SysTick은 코어마다 따로다.** 한쪽에서만 설정하면 다른 코어는 1 ms 틱을 받지 못해 `TM_PERIOD`가 서지
  않는다. `isr_systick()`은 벡터 테이블이 공유라 양쪽에서 같은 함수가 불린다.
- **시간축을 양쪽이 전진시키면 시계가 두 배로 간다.** `pif_sigTimer1ms()`가 `PIF_CORE_ID()`를 보고
  갈라 주므로 호출하는 쪽은 신경 쓸 것이 없지만, 직접 `pif_cumulative_timer1ms`를 올리면 안 된다.
- **내부 플래시에 쓰는 동안 두 코어가 모두 멈춘다.** XIP이기 때문이고, 상대 코어를
  `multicore_lockout`으로 세우지 않으면 그 코어가 지워지는 중인 플래시에서 코드를 읽는다. 1 ms 틱도
  그동안 유실된다.
- **태스크는 코어를 건너지 않는다.** 다른 코어가 소유한 태스크에 `pifTask_SetTrigger()` 같은 호출을 하면
  `E_WRONG_CORE`로 거절된다.
- **코어 사이의 "나이"는 부호 있는 뺄셈이다.** 자기 시각을 상대의 슬롯보다 먼저 읽으므로, 그 사이에 상대가
  창을 닫거나 생존 신호를 갱신하면 상대의 시각이 **내 시각보다 앞선다.** 부호 없이 빼면 0이어야 할 값이
  4294967ms(또는 4294967295us)로 나온다. 위에서 본 대로 두 코어의 창이 고정된 간격으로 벌어져 있어,
  한번 그 경계에 앉으면 **우연이 아니라 부팅마다 재현된다.** `_taskReport()`와 `hb`가 둘 다 `int32_t`로
  받아 음수를 0으로 깎는 이유다.
- **USB CDC가 코어를 0.5초 붙잡을 수 있다.** 호스트가 붙었는데 읽어 가지 않으면 pico-sdk가
  `PICO_STDIO_USB_STDOUT_TIMEOUT_US`(기본 500000)만큼 기다렸다가 버린다. 로그 싱크는 코어 0의 태스크
  안에서 돌므로 **그동안 코어 0이 멈추고**, 부하 숫자와 `hb`의 `age`가 그만큼 틀어진다. 부하를 재는
  예제에서는 이 값을 작게 잡는 편이 낫다. UART도 공짜는 아니다 — 115200에서 한 줄(60자)이 5 ms다.
