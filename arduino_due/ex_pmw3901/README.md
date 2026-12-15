# ex_pmw3901

PixArt PMW3901 **옵티컬 플로우 센서**를 SPI로 붙여 바닥이 얼마나 흘러갔는지 재는 예제다. 아래를 보는 작은 카메라가 한 프레임과 다음 프레임을 견주어 그림이 얼마나 움직였는지를 **카운트** 단위로 내놓는다.

거리계(`ex_vl53l1x`, `ex_hc_sr04`)와 달리 **위치도 높이도 재지 않는다.** 재는 것은 움직임이고, 그것도 각도다. 카운트가 몇 mm인지는 **렌즈가 바닥에서 얼마나 떠 있는지**에 달려 있고, 그 높이는 다른 것이 재 주어야 한다. 드론이라면 하방 거리계가 그 일을 하고, 이 예제에서는 `height` 명령으로 사람이 알려 준다.

```
app_main.cpp          _evtPmw3901Read(result, PifPmw3901Motion*)
      |                   delta_x / delta_y / squal / shutter / motion / valid
  PifPmw3901          (pif/include/sensor/flow/pif_pmw3901.h)
      |   읽기 태스크 10ms마다: 모션 버스트 12바이트를 한 칩 셀렉트로
  PifSpiPort          SDT_BUS 장치 — 칩 셀렉트를 드라이버가 직접 잡는다
      |
port_main.cpp: Arduino SPI 라이브러리 (SPI0)
      |
PMW3901   SCK/MOSI/MISO + CS + MOTION(선택)
```

> **초기화 시퀀스 출처**: PixArt는 이 칩이 뭔가를 보기 전에 받아야 하는 레지스터 목록의 의미를 공개하지 않는다. 데이터시트는 "performance optimisation"이라고만 하고 만다. 그래서 `pif_pmw3901`이 쓰는 그 목록은 Pimoroni `pmw3901-python`(MIT)에서 가져왔다. `pif/THIRD_PARTY_NOTICES.md`에 적어 두었다.

## 1. 연결

**칩은 1.8~3.6V**이고 핀은 5V를 견디지 못한다. 레귤레이터가 달린 브레이크아웃(Bitcraze Flow Breakout, Pimoroni PMW3901 등)은 VIN에 5V를 넣어도 되지만, 맨 모듈은 3.3V를 넣어야 한다. Due는 어느 쪽이든 버스를 3.3V로 몰기 때문에 칩이 바라는 전압과 맞는다.

| PMW3901 | Due 핀 | 비고 |
|---|---|---|
| VIN | **5V** 또는 **3.3V** | 보드에 쓰인 대로 |
| GND | GND | |
| SCK | **76** | ICSP 헤더 3번과 같은 선 |
| MOSI | **75** | ICSP 헤더 4번 |
| MISO | **74** | ICSP 헤더 1번 |
| CS | **10** | |
| MOTION | **2** | 선택. 읽을 움직임이 있으면 LOW로 간다 |

- 핀은 `port_main.cpp`의 `PMW3901_CS_PIN`, `PMW3901_MOTION_PIN`이다.
- SPI 선 셋은 **Due의 ICSP 헤더**에 모여 있다. 보드 가운데 6핀 헤더가 그것이고, 74/75/76번 핀과 같은 선이다. Uno와 달리 **D11~D13에는 SPI가 나오지 않는다.**
- 칩은 **SPI 모드 3, 최대 2MHz**다. 둘 다 드라이버가 알고 포트에 요구하므로 `port_main.cpp`에는 숫자가 없다.

### MOTION은 왜 선택인가

**안 달아도 동작한다.** 읽기 태스크가 10ms마다 칩을 읽기 때문이다. MOTION을 달면 그 태스크를 **움직임이 생긴 바로 그 순간으로 앞당길** 뿐이다(`pifPmw3901_sigReceiveMotion()`). 엣지 방향이 틀려도 망가지지 않는다 — 움직임이 태스크의 다음 주기에 읽힐 뿐이다. 반대로 물려 있으면 `PMW3901_MOTION_EDGE`를 `RISING`으로, 모르겠으면 `CHANGE`로 두면 된다.

### 센서를 어디에 둘 것인가

| | |
|---|---|
| 높이 | **80mm 이상.** 그보다 가까우면 렌즈의 초점 밖이라 아무것도 못 본다 |
| 바닥 | 무늬가 있어야 한다. 민무늬 흰 장판, 유리, 거울은 안 본 것과 같다 |
| 빛 | 어두우면 셔터가 열리고 `Sq`가 떨어진다. 60 lux 아래면 보조광이 필요하다 |
| 렌즈 | 지문이 묻으면 신호가 크게 떨어진다 |

프로펠러 아래에 달 때는 **진동**도 문제가 된다. 진동은 그림을 흔드는 움직임이라 칩이 그대로 움직임으로 읽는다.

## 2. 무엇을 하나

`portSetup()`은 CS를 HIGH로 세우고, SPI와 로그와 LED와 SPI 포트를 세운다. 센서는 `appSetup()`에서 만든다.

```c
if (!pifPmw3901_Init(&g_pmw3901, PIF_ID_AUTO, &g_spi_port, NULL)) return FALSE;

if (!pifPmw3901_SetOrientation(&g_pmw3901, FLOW_ORIENTATION)) return FALSE;

if (!pifPmw3901_AttachTaskForReading(&g_pmw3901, PIF_ID_AUTO, FLOW_READ_MS, _evtPmw3901Read, TRUE, NULL))
	return FALSE;
portPmw3901AttachInterrupt();
```

`pifPmw3901_Init()`이 하는 일은 적지 않다.

1. 칩을 리셋하고(0x3A에 0x5A) 20ms 기다린다.
2. 움직임 레지스터 다섯 개를 읽어 리셋이 남긴 것을 비운다.
3. **94번의 레지스터 쓰기**로 된 목록을 써 넣는다. 중간에 칩에게 두 번 묻고 그 답에 따라 갈래가 갈린다. 이 목록을 받기 전의 칩은 아무것도 보지 못한다.
4. 제품 ID가 0x49인지 본다. 아니면 `E_WRONG_DATA`다 — **버스에 아무것도 없을 때 읽히는 값을 센서로 착각하지 않게 하는 관문**이다.
5. 목록이 지나가면서 설정해 둔 방향 레지스터를 되읽어 인스턴스에 적어 둔다.

3번 안에 10ms와 240ms의 대기가 들어 있어서 **`Init()`은 CPU를 3분의 1초쯤 붙잡는다.** 태스크가 아니라 `appSetup()`에 있는 이유다.

### 왜 칩 셀렉트를 드라이버가 직접 잡는가

이 칩은 레지스터로 말하지만, 보통의 MEMS 센서처럼 `PifDeviceReg`에 얹히지 않는다. **읽기에서 주소와 데이터 사이에 35µs를 요구하기 때문**이다(데이터시트의 tSRAD). 레지스터 전송은 그 둘을 붙여 보내므로 그 자리가 없다.

그래서 `pif_pmw3901`은 포트에 **`SDT_BUS` 장치**로 붙어 칩 셀렉트를 직접 잡고 중간에서 기다린다. 기다리는 동안 CPU를 쥐고 있지만(`pif_Delay1us`), 런타임에는 **읽기 한 번당 35µs 한 번**뿐이다. 10ms마다 읽으면 0.35%다.

쓰기 비트도 거꾸로다. 대부분의 센서는 주소 bit7이 **읽기**를 뜻하는데 이 칩은 **쓰기**다. 그래서 `iaddr_read_bit`을 쓸 수 없고 드라이버가 직접 비트를 붙인다.

### 포트가 모드까지 반영해야 한다

`port_main.cpp`의 `_actSpiSetup()`은 장치가 요구한 클럭과 모드를 버스에 올린다. 클럭만 바꾸고 모드를 두는 포트에 이 칩을 붙이면 **조용히 틀린 모드로 돌아간다.**

```c
switch (p_owner->_mode) {
case 0:		SPI.setDataMode(SPI_MODE0);	break;
...
default:	SPI.setDataMode(SPI_MODE3);	break;
}
```

`SPI.setDataMode(p_owner->_mode)`라고 쓰면 안 된다. **SAM에서 `SPI_MODEn`은 0~3이 아니다** — `SPI_MODE1`이 0x00이고 `SPI_MODE3`이 0x01이다. 모드 번호를 그대로 넘기면 엉뚱한 모드가 걸린다.

| | 값 | 왜 |
|---|---|---|
| `FLOW_READ_MS` | 10 | 읽기 주기. 칩이 읽기와 읽기 사이의 움직임을 더해 두므로 **놓치는 샘플이란 없고**, 움직임을 얼마나 잘게 자르느냐의 문제다 |
| `FLOW_ORIENTATION` | `NONE` | 축 방향. 5장 |
| `FLOW_HEIGHT_MM` | 100 | 렌즈 높이. `height` 명령으로 바꾼다 |
| `FLOW_SCALE` | 0 | 1라디안당 카운트. 0이면 mm로 바꾸지 않고 카운트만 찍는다. 6장 |

**읽으면 칩의 움직임이 비워진다.** 그래서 한 번 읽은 움직임은 다시 나오지 않고, 놓친 읽기는 그만큼의 움직임이 사라진 것이다. 거리계와 달리 "다음에 다시 읽으면 된다"가 통하지 않는다.

## 3. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 12개, 소스 12개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`f:/github/pif-example`와 `f:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. 별도 라이브러리는 필요 없다. **SPI**는 Due 코어에 들어 있고 `.project`가 그것을 링크한다.
4. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, `libraries/SPI/src`, `../../../pif/include`.

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c
pif/source/communication/ pif_device_reg.c pif_spi.c pif_transport.c pif_uart.c
pif/source/display/       pif_led.c
pif/source/sensor/flow/   pif_pmw3901.c
```

`pif_device_reg.c`는 이 예제가 직접 쓰지는 않지만 `pif_spi.c`가 기댄다. 타이머 매니저(`pif_timer*.c`)는 들어 있지 않다. LED의 깜박임도 태스크라 이 예제에는 타이머가 하나도 없다.

## 4. 결과 보기

Programming 포트를 115200bps로 연다. L LED는 0.5초마다 깜박이는 **하트비트**다.

```
****************************************
***            ex_pmw3901            ***
***       Dec 15 2026 15:48:32       ***
****************************************

00.000 T 00/01/01 00:00
00.000 I Rev=1 Read=10ms Orientation=0x00 Height=100mm Scale=0
00.000 I Task=6/6  Type 'help' for the commands

00.993 I Flow: X:297 Y:-99 Sq:85 Sh:0x0A5E N:99/99/0 Sum X:297 Y:-99
01.986 I Flow: X:297 Y:-99 Sq:85 Sh:0x0A5E N:99/99/0 Sum X:594 Y:-198
01.991 I Surface: lost Sq:8 Sh:0x1F5E
02.979 I Flow: X:0 Y:0 Sq:8 Sh:0x1F5E N:99/0/0 Sum X:594 Y:-198
02.981 I Surface: seen Sq:85 Sh:0x0A5E
03.972 I Flow: X:297 Y:-99 Sq:85 Sh:0x0A5E N:99/99/0 Sum X:891 Y:-297
```

읽기는 초당 99번 나온다. 그것을 전부 찍으면 로그가 넘치므로, **볼 수 있던 바닥이 안 보이게 되거나 다시 보이게 될 때만** 한 줄을 내고 움직임 자체는 1초마다 보고한다.

| 항목 | 뜻 |
|---|---|
| `X` `Y` | 지난 1초 동안의 카운트. 방향 설정이 끝난 뒤의 축이다 |
| `Sq` | 그 프레임에서 칩이 본 특징의 수(squal). 적으면 믿을 것이 적다 |
| `Sh` | 셔터가 열려 있던 길이. 위쪽 바이트가 `0x1F`면 **빛을 최대로 받고 있다** |
| `N` | 지난 1초의 읽기 횟수 / 그중 쓸 만한 것 / 실패한 읽기 |
| `Sum` | `flow zero` 이후의 누적. 스케일이 정해져 있으면 mm로 바뀐다 |

### 쓸 만한 읽기란

칩은 **볼 수 없는 움직임도 숫자로 내놓는다.** 바닥이 너무 멀거나 어둡거나 민무늬면 그 카운트는 움직임이 아니라 잡음이다. 칩은 그것을 `Sq`와 셔터로 알려 준다.

`PifPmw3901Motion::valid`가 그 판단을 담는다. 규칙은 하나다 — **움직임이 있었고**, 그것이 **특징이 너무 적은 채로 셔터가 활짝 열린 상태에서 나온 것이 아닐 것**(`Sq < 0x19` 이면서 셔터 상위가 `0x1F`). 위 기록의 2초대가 그 경우다. 읽기는 계속 들어오지만(`N:99/0/0`) 누적은 그대로 선다.

문턱은 `pif_conf.h`의 `PIF_PMW3901_SQUAL_MIN`과 `PIF_PMW3901_SHUTTER_UPPER_MAX`다.

**아무것도 안 나오고 LED도 안 깜박인다면** `portSetup()`이나 `appSetup()`이 FALSE를 돌려준 것이다. 그때 `pif_Init()`은 `pif_Exit()`으로 태스크를 전부 지우는데, 로그는 UART 송신 태스크로만 나가므로 쌓인 줄이 끝내 나오지 않는다. 즉 **화면이 비어 있는 것 자체가 설정 실패의 신호**다. 가장 흔한 원인은 배선과 모드다. `flow reg 00`이 0x49를 돌려주는지가 첫 관문인데 그조차 못 가 보고 멈추므로, CS 핀과 ICSP 헤더부터 확인하라.

## 5. 축 방향 정하기

칩의 x·y가 기체의 앞뒤·좌우와 맞는다는 보장은 없다. 레지스터 0x5B가 그것을 맞춰 준다 — 비트 셋이면 **먼저 바꿔 끼우고(swap), 그다음에 뒤집는다(invert)**.

맞추는 법은 간단하다. 센서를 80mm 이상 띄워 두고,

1. `orient none`으로 칩의 본래 축에서 시작한다.
2. 보드를 **앞으로만** 천천히 민다. `Flow:` 줄에서 어느 축이 움직이는지 본다.
3. 움직인 것이 `Y`라면 `orient swap`을 더한다.
4. `X`가 움직이되 부호가 반대라면 `orient x`를 더한다. `Y`도 마찬가지로 `orient y`다.
5. 정해진 조합을 `app_main.cpp`의 `FLOW_ORIENTATION`에 박는다.

단어는 더해진다. `orient swap y`는 둘을 한꺼번에 건 하나의 설정이다.

```
FLOW> orient swap y
  Orientation=0xC0 swap y
```

`pifPmw3901_Init()`이 쓰는 목록이 지나가면서 이 레지스터를 0xA0으로 두고 간다. 그래서 **`SetOrientation()`은 `Init()` 뒤에 불러야** 하고, `appSetup()`이 그렇게 하고 있다.

## 6. 터미널에서 더 해 보기

높이와 스케일은 **센서를 들고 바닥 위에 서 있는 동안** 맞춰 보고 싶은 값이다. 그래서 pif의 로그 명령줄(`PIF_LOG_COMMAND`)을 붙여 두었다.

```
FLOW> help
Available commands:
  help - This command
  version - Print version
  task - Print task
  status - Set and print status
  flow - Sensor
	[zero | reg <hex>]
  orient - Which way the axes run
	[none | swap | x | y] ...
  height - Height of the lens
	[<mm>]
  cal - Counts for one radian
	[start | stop <mm> | set <counts>]
```

**로그와 명령줄이 같은 포트를 쓴다.** 1초마다 나오는 `Flow:` 줄이 타이핑 중간에 끼어든다. 아래 기록은 그 끼어든 줄을 걷어낸 것이다.

| 명령 | 하는 일 |
|---|---|
| `flow` | 지금 설정과 마지막 읽기, 누적 |
| `flow zero` | 누적을 0으로 |
| `flow reg <hex>` | 레지스터 하나 읽기. `flow reg 00`이 0x49면 칩이 살아 있다 |
| `orient ...` | 축 방향. 5장 |
| `height <mm>` | 렌즈 높이 |
| `cal` | 지금 스케일과 보정 진행 상황 |
| `cal start` | 누적을 기준점으로 잡고 시작 |
| `cal stop <mm>` | 실제로 민 거리를 알려 주고 끝낸다 |
| `cal set <counts>` | 재지 않고 바로 써 넣기 |

### 카운트를 mm로 바꾸기

칩이 주는 것은 **각도**다. 같은 1mm를 움직여도 높이가 두 배면 카운트는 절반이 된다. 그래서 거리로 바꾸려면 두 가지가 필요하다.

```
거리 = 카운트 / (1라디안당 카운트) × 높이
```

높이는 사람이(혹은 거리계가) 알려 준다. **1라디안당 카운트는 렌즈의 것**이어서 보드마다 다르고, 다른 보드의 숫자를 가져다 쓰는 것은 추측이다. 그래서 재야 한다.

1. 센서를 바닥에서 일정한 높이로 띄우고 `height <mm>`으로 그 높이를 알려 준다.
2. `cal start`
3. 보드를 **한 방향으로 정확히 잰 거리만큼** 민다. 높이는 그대로 두어야 한다.
4. `cal stop <민 거리 mm>`

```
FLOW> height 200
  Height=200mm Scale=0

FLOW> cal start
  Slide the board one way at 200mm, then: cal stop <mm>

FLOW> cal
  Scale=0 counts/rad Height=200mm Running=yes
  So far X:9 Y:-3

FLOW> cal stop 100
  Counted X:189 Y:63 over 100mm at 200mm
  Scale=378 counts/rad
```

두 축 중 **더 많이 움직인 쪽**을 민 축으로 본다. 다른 쪽은 손이 흔들린 양이다. 앞뒤 어느 쪽으로 밀어도 되고, 카운트가 10도 안 되면 보드가 움직이지 않았다고 보고 거절한다.

스케일이 정해지면 보고 줄의 누적이 mm로 바뀐다.

```
03.972 I Flow: X:297 Y:-99 Sq:85 Sh:0x0A5E N:99/99/0 Sum X:471mm Y:-157mm
```

(위 숫자들은 7장의 에뮬레이터에서 뽑은 것이라 실제 렌즈의 값이 아니다. 실물에서는 보통 수천 단위가 나온다.)

높이가 바뀌면 거리도 따라 바뀌지만 **스케일은 그대로다.** 그것이 각도로 재어 두는 이유다 — 한 번 재어 두면 높이가 달라져도 다시 잴 필요가 없다. 전원이 끊기면 사라지므로, 쓸 만한 값이 나오면 적어 두었다가 `FLOW_SCALE`에 박는 것이 보통이다.

### 신호 수집

이것만은 컴파일 시간이다. `pif_conf.h`의 `PIF_COLLECT_SIGNAL`과 `PIF_COLLECT_SIGNAL_PMW3901`을 켜면 두 축의 카운트와 `Sq`와 셔터가 VCD로 떨어진다.

### 어떻게 붙어 있나

명령줄 자체는 세 군데다.

| 파일 | 무엇 |
|---|---|
| `pif_conf.h` | `#define PIF_LOG_COMMAND` |
| `port_main.cpp` | `actLogReceiveData()`와 `pifUart_AttachRxTask(..., 50000, NULL)` |
| `app_main.cpp` | `c_cmd_table[]`, 처리 함수들, `pifLog_UseCommand(48, c_cmd_table, "\nFLOW> ")` |

수신 태스크를 50ms로 둔 것은 타이핑과 메아리 사이의 지연이 느껴지지 않을 만한 값이어서다(`exTerminal`은 200ms다). 명령 처리기 안에서는 **`argv[0]`이 명령 이름이 아니라 첫 번째 인자**이고 `argc`는 인자 개수다.

## 7. 검증한 범위

**실제 PMW3901과 실제 Due로는 시험하지 않았다.** 이 환경에 ARM 툴체인도 보드도 없다.

대신 호스트에서 이렇게 확인했다.

- `app_main.cpp`, `port_main.cpp`, `ex_pmw3901.cpp`를 `Arduino.h`/`SPI.h` 스텁과 함께 `-Wall -Wextra` 경고 없이 컴파일하고, 3장에 적은 pif 소스 12개와 미해결 심볼 없이 링크했다.
- 그 스텁의 `SPI`를 pif 시험에 쓰는 **PMW3901 에뮬레이터**(`pif/test/sensor/pmw3901_emu.h`)에 물려 예제를 그대로 돌렸다. 4장의 로그가 그 결과다.
  - `_actSpiSetup()`이 버스에 올린 것이 **`SPI_MODE3`(SAM에서 0x01)와 분주비 42**(84MHz ÷ 42 = 2MHz)였다. 드라이버가 요구한 모드와 클럭이 포트를 지나 버스까지 간다는 뜻이다.
  - 설정이 **쓰기 95번**(리셋 1 + 목록 94)으로 끝나고, 제품 ID가 0x49로 읽히고, 리비전이 인스턴스에 들어갔다.
  - 읽기 태스크가 10ms마다 **모션 버스트를 한 칩 셀렉트로** 읽고 초당 99번 이벤트를 올린다.
  - 바닥이 안 보이는 구간(`Sq` 8, 셔터 0x1F)에서 누적이 서고 `N:99/0/0`이 되며, 돌아올 때 `Surface: seen`이 뜬다.
- 같은 스텁의 `Serial.read()`에 **명령을 대신 쳐 넣어** 6장의 명령을 하나씩 돌렸다. `help`/`flow`/`flow zero`/`flow reg`/`orient`/`height`/`cal` 전부와, 보정을 시작해 카운트가 쌓인 뒤 끝내 스케일이 나오고 보고 줄이 mm로 바뀌는 것까지다. 카운트가 모자랄 때 거절하는 길도 확인했다.
- `pif` 쪽 `test/sensor/test_pif_pmw3901.c`의 12개 시험이 모두 통과한다.

에뮬레이터는 레지스터와 버스의 동작을 흉내 낼 뿐이다. **광학도, 타이밍도, 방향 레지스터가 카운트에 미치는 효과도 흉내 내지 않는다** — `orient`는 레지스터에 값이 들어가는 것까지만 확인한 것이지, 축이 실제로 바뀌는 것을 본 것이 아니다. 35µs 대기가 실물에서 충분한지, MOTION의 엣지 방향, 실제 렌즈의 1라디안당 카운트는 보드를 보고 맞출 것.
