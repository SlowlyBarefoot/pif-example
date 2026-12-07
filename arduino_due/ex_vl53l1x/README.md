# ex_vl53l1x

ST VL53L1X **ToF(Time-of-Flight) 레이저 거리 센서**를 I2C로 붙여 거리를 재는 예제다. 940nm VCSEL이 쏜 빛이 표적에서 돌아오는 시간을 재어 **mm 단위**로 내놓는다. 길게 잡으면 약 4m, 짧게 잡으면 약 1.3m까지다.

초음파(`ex_hc_sr04`)와 달리 트리거 핀도 에코 핀도 없다. **장치가 알아서 반복 측정**하고, 한 번 끝날 때마다 GPIO1을 올리고 결과 레지스터를 채워 둔다. 응용이 할 일은 그것을 읽고 인터럽트를 지워 주는 것뿐이며, 이 예제에서는 `pifVl53l1x`의 읽기 태스크가 그 일을 한다.

```
app_main.cpp          _evtVl53l1xRead(result, PifVl53l1xResult*)
      |                   distance / range_status / signal_rate / ambient_rate / spad_count
  PifVl53l1x          (pif/include/sensor/range/pif_vl53l1x.h)
      |   읽기 태스크 10ms마다: CheckForDataReady -> GetResult -> ClearInterrupt
  PifI2cPort          16비트 레지스터 주소 (isize = 2)
      |
port_main.cpp: Wire 또는 i2c.c(TWI)
      |
VL53L1X   SDA/SCL + GPIO1(선택) + XSHUT(선택)
```

> **레지스터 출처**: ST는 VL53L1X의 레지스터 맵을 공개하지 않는다. 데이터시트에는 부품 설명만 있고 레지스터는 없다. 그래서 `pif_vl53l1x`의 레지스터 주소와 설정 블록은 ST의 ULD(STSW-IMG009, BSD-3-Clause)에서 가져왔다. `pif/THIRD_PARTY_NOTICES.md`에 적어 두었다.

## 1. 연결

**칩 자체는 2.6~3.5V**이고 핀은 5V를 견디지 못한다. 레귤레이터와 레벨 시프터가 달린 브레이크아웃(Pololu, GY-53L1 등)은 VIN에 5V를 넣어도 되지만, 맨 칩이나 레귤레이터 없는 보드는 3.3V를 넣어야 한다. Due는 어느 쪽이든 버스를 3.3V로 몰기 때문에 칩이 바라는 전압과 맞는다.

| VL53L1X | Due 핀 | 비고 |
|---|---|---|
| VIN | **3.3V** | 레귤레이터가 달린 보드만 5V |
| GND | GND | |
| SDA | **20** | |
| SCL | **21** | |
| GPIO1 | **2** | 선택. 측정이 끝나면 활성 레벨로 간다 |
| XSHUT | **3** | 선택. LOW면 칩이 리셋 상태로 멈춘다 |

- 핀은 `port_main.cpp`의 `PIN_TOF_GPIO1`, `PIN_TOF_XSHUT`다.
- 풀업은 대개 브레이크아웃에 달려 있다. 없다면 SDA/SCL에 각각 4.7k를 3.3V로 올린다.
- 센서 앞 유리나 아크릴은 **크로스토크**가 되어 가까운 거리를 실제보다 짧게 만든다. 덮개를 씌운다면 4장의 `pifVl53l1x_SetXtalk()`를 보라.
- 렌즈에 지문이 묻으면 신호가 크게 떨어진다.

### GPIO1과 XSHUT은 왜 선택인가

**GPIO1을 안 달아도 동작한다.** 읽기 태스크가 10ms마다 장치에 "측정 끝났나"를 I2C로 물어보기 때문이다. GPIO1을 달면 그 태스크를 **측정이 끝난 바로 그 순간으로 앞당길** 뿐이다(`pifVl53l1x_sigReceiveInterrupt()`). 엣지 방향이 틀려도 망가지지 않는다 — 측정이 태스크의 다음 주기에 읽힐 뿐이다. 보드가 반대로 물려 있으면 `TOF_INTERRUPT_EDGE`를 `FALLING`으로, 모르겠으면 `CHANGE`로 두면 된다.

**XSHUT도 안 달아도 동작한다.** 대부분의 브레이크아웃이 풀업해 두기 때문이다. 이 예제가 굳이 모는 이유는 두 가지다. 하나는 Due를 리셋했을 때 칩도 전원을 다시 넣은 것과 같은 상태에서 시작하게 하려는 것이고, 다른 하나는 **여러 개를 한 버스에 다는 길**(5장)을 열어 두기 위해서다.

## 2. 무엇을 하나

`portSetup()`은 XSHUT을 10ms 내렸다 올려 칩을 다시 띄우고, Wire를 400kHz로 열고, 로그와 LED와 I2C 포트를 세운다. 거리 센서는 `appSetup()`에서 만든다.

```c
if (!pifVl53l1x_Init(&g_vl53l1x, PIF_ID_AUTO, &g_i2c_port, VL53L1X_I2C_ADDR, NULL)) return FALSE;

if (!pifVl53l1x_SetDistanceMode(&g_vl53l1x, TOF_DISTANCE_MODE)) return FALSE;
if (!pifVl53l1x_SetTimingBudget(&g_vl53l1x, TOF_TIMING_BUDGET_MS)) return FALSE;
if (!pifVl53l1x_SetInterMeasurementPeriod(&g_vl53l1x, TOF_PERIOD_MS)) return FALSE;

if (!pifVl53l1x_AttachTaskForReading(&g_vl53l1x, PIF_ID_AUTO, TOF_READ_MS, _evtVl53l1xRead, TRUE, NULL))
	return FALSE;
portVl53l1xAttachInterrupt();

if (!pifVl53l1x_StartRanging(&g_vl53l1x)) return FALSE;
```

`pifVl53l1x_Init()`이 하는 일은 적지 않다.

1. 펌웨어가 뜰 때까지 기다린다(전원 후 1.2ms).
2. 모델 ID가 0xEACC인지 본다. 아니면 `E_WRONG_DATA`다 — **I2C에 아무것도 없을 때 읽히는 0을 센서로 착각하지 않게 하는 관문**이다.
3. 레지스터 0x2D부터 0x87까지 **91개의 설정 레지스터**를 쓴다. 이 칩은 이 블록을 받기 전에는 거리를 재지 못한다.
4. 측정을 한 번 돌려 VHV와 위상을 보정하고, 그 결과를 버린다.

4번 때문에 **`Init()`은 CPU를 약 100ms 붙잡는다.** 태스크가 아니라 `appSetup()`에 있는 이유다. 3번은 레지스터를 **한 개씩** 쓴다. 91바이트를 한 번에 보내면 Wire의 32바이트 버퍼를 넘기는데, 이 블록은 `Init()` **안에서** 나가므로 응용이 `max_transfer_size`를 미리 걸어 둘 자리가 없다. 한 개씩 쓰면 어떤 포트로든 들어간다. 400kHz에서 약 10ms, 100kHz에서 약 40ms이고, 바로 뒤에 100ms를 기다리는 마당이라 문제가 되지 않는다.

| | 값 | 왜 |
|---|---|---|
| `TOF_DISTANCE_MODE` | `LONG` | 약 4m. `SHORT`는 1.3m이지만 밝은 곳에서 더 강하고, 15ms 버짓은 `SHORT`에만 있다 |
| `TOF_TIMING_BUDGET_MS` | 50 | 한 번 재는 데 드는 시간. 길수록 멀리·조용하게, 짧을수록 초당 많이 |
| `TOF_PERIOD_MS` | 55 | 측정 시작 간격. 버짓 이상이어야 하고 몇 ms 여유를 두라는 것이 데이터시트다. 0이면 장치가 끝나는 대로 다음을 시작한다 |
| `TOF_READ_MS` | 10 | 읽기 태스크의 폴링 주기. 한 측정 안에 다섯 번 들어간다 |

버짓은 15/20/33/50/100/200/500ms 중 하나여야 한다(15는 `SHORT`만). 그 밖의 값은 `E_INVALID_PARAM`이다. 거리 모드를 바꾸면 버짓이 **다시 쓰인다** — 장치는 버짓을 매크로 주기 단위로 세는데 그 길이를 VCSEL 주기가 정하기 때문이다. 그래서 `SHORT`에서 15ms를 쓰다가 `LONG`으로 가려 하면 실패하고 모드가 그대로 남는다.

## 3. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 12개, 소스 12개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`f:/github/pif-example`와 `f:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. 별도 라이브러리는 필요 없다. **Wire**는 Due 코어에 들어 있고 `.project`가 그것을 링크한다.
4. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, `libraries/Wire/src`, `../../../pif/include`.

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c
pif/source/communication/ pif_device_reg.c pif_i2c.c pif_transport.c pif_uart.c
pif/source/display/       pif_led.c
pif/source/sensor/range/  pif_vl53l1x.c
```

타이머 매니저(`pif_timer*.c`)는 들어 있지 않다. LED의 깜박임도 태스크라 이 예제에는 타이머가 하나도 없다.

I2C는 두 갈래로 되어 있다. `app_port.h`의 `USE_I2C_WIRE`를 주석 처리하면 Wire 대신 이 폴더 옆의 `i2c.c`(Atmel TWI 드라이버)를 쓴다. 그때는 `.project`가 이미 링크해 둔 `i2c.c`/`i2c.h`가 쓰인다.

## 4. 결과 보기

Programming 포트를 115200bps로 연다. L LED는 0.5초마다 깜박이는 **하트비트**다.

```
****************************************
***            ex_vl53l1x            ***
***       Dec  7 2026 14:16:49       ***
****************************************

00.000 T 00/01/01 00:00
00.000 I Mode=long Budget=50ms Period=55ms Poll=10ms
00.000 I Task=6/6  Type 'help' for the commands
```

측정은 초당 17~18번 나온다. 그것을 전부 찍으면 로그가 넘치므로, **상태가 바뀔 때만** 한 줄을 내고 거리 자체는 1초마다 보고한다.

```
00.010 I Status: 0(ok) D:1000mm
01.002 I Range: D:1000mm St:0(ok) Sig:2048 Amb:256 SPAD:16 N:17/0
02.002 I Range: D:2480mm St:0(ok) Sig:768 Amb:272 SPAD:36 N:17/0
03.013 I Status: 2(signal) D:0mm
04.002 I Range: D:0mm St:2(signal) Sig:32 Amb:320 SPAD:88 N:17/0
04.213 I Status: 0(ok) D:310mm
```

| 항목 | 뜻 |
|---|---|
| `D` | 표적까지의 거리(mm). **상태가 0일 때만 쓸 수 있다** |
| `St` | 그 측정의 상태. 아래 표 |
| `Sig` | 표적에서 돌아온 신호. SPAD당 kcps |
| `Amb` | 그 측정이 뚫고 지나가야 했던 주변광. 같은 단위 |
| `SPAD` | 장치가 쓴 SPAD 개수. 신호에 맞추어 장치가 고른다 |
| `N` | 지난 1초의 측정 횟수 / 실패한 읽기 횟수 |

상태 값은 이렇다.

| 값 | 이름 | 언제 |
|---|---|---|
| 0 | ok | 거리가 쓸 만하다 |
| 1 | sigma | 측정의 흩어짐이 시그마 문턱을 넘었다 |
| 2 | signal | 돌아온 신호가 문턱 아래다. **표적이 없거나 너무 멀 때 보통 이것이다** |
| 3 | too near | 표적이 잴 수 있는 것보다 가깝다 |
| 4 | out of bounds | 돌아온 빛의 위상이 유효 창 밖이다 |
| 5 | hardware | 장치가 하드웨어 오류를 보고했다 |
| 7 | wraparound | 사거리 밖 표적이 접혀 들어왔다. **먼 벽이 짧은 거리로 나타난다** |
| 255 | none | 측정이 없거나, 장치가 이름 붙이지 않은 상태 |

`Sig`와 `Amb`를 같이 보는 것이 쓸모 있다. 밝은 곳에서 `Amb`가 오르고 `Sig`가 그에 묻히면 상태가 2로 떨어진다. 그럴 때 `SHORT` 모드로 바꾸거나 버짓을 늘리면 나아진다.

**아무것도 안 나오고 LED도 안 깜박인다면** `portSetup()`이나 `appSetup()`이 FALSE를 돌려준 것이다. 그때 `pif_Init()`은 `pif_Exit()`으로 태스크를 전부 지우는데, 로그는 UART 송신 태스크로만 나가므로 쌓인 줄이 끝내 나오지 않는다. 즉 **화면이 비어 있는 것 자체가 설정 실패의 신호**다. 이 예제에서 가장 흔한 원인은 배선과 주소다. 같은 폴더의 [ex_i2c_scan](../ex_i2c_scan)으로 0x29가 보이는지 먼저 확인하라.

## 5. 여러 개를 한 버스에

VL53L1X는 전부 0x29에서 깨어난다. 그래서 한 버스에 여러 개를 달려면 **한 번에 하나씩만 깨워 주소를 옮겨야** 한다. XSHUT이 그 스위치다.

1. 모든 XSHUT을 LOW로 내려 전부 재운다.
2. 첫 번째 XSHUT만 HIGH로 올리고, `pifVl53l1x_Init()`에 0x29를 준 뒤 `pifVl53l1x_SetI2cAddress()`로 0x30으로 옮긴다.
3. 두 번째 XSHUT을 올린다. 이것은 0x29에서 깨어나는데 첫 번째는 이미 0x30에 있으므로 부딪히지 않는다. 같은 식으로 0x31로 옮긴다.
4. 나머지도 같다.

`pifVl53l1x_SetI2cAddress()`는 쓰기가 **지금 주소로** 나가고, 그 ACK 이후부터 장치와 인스턴스가 **둘 다** 새 주소를 쓴다. 옮긴 주소는 전원이 끊기면 사라지므로 매번 다시 해야 한다.

이 예제는 센서 하나만 다루므로 `pifI2cPort_Init(&g_i2c_port, PIF_ID_AUTO, 1)`로 장치 자리를 하나만 잡는다. 늘릴 때는 그 숫자와 `TASK_SIZE`도 같이 올린다.

## 6. 터미널에서 더 해 보기

여기까지의 값은 전부 컴파일 시간에 박혀 있다. 시야를 좁히거나 버짓을 줄여 보려면 고치고 다시 올려야 하는데, 그런 것은 **표적을 들고 센서 앞에 서 있는 동안** 해 보고 싶은 일이다. 그래서 pif의 로그 명령줄(`PIF_LOG_COMMAND`)을 붙여 두었다.

시리얼 창에서 `help`를 치면 이것이 나온다.

```
TOF> help
Available commands:
  help - This command
  version - Print version
  task - Print task
  status - Set and print status
  tof - Sensor
	[start | stop | mode short|long | budget <ms> | period <ms>]
  roi - Region of interest
	[<x> <y> | centre <spad>]
  window - Report only some measurements
	[off | below|above|out|in <low> <high>]
  filter - Reject weak measurements
	[signal <kcps> | sigma <mm>]
  cal - Calibrate
	[offset <mm> | xtalk <mm> | set offset|xtalk <n> | stop]
```

**로그와 명령줄이 같은 포트를 쓴다.** 1초마다 나오는 `Range:` 줄이 타이핑 중간에 끼어든다. 보기 싫으면 `tof stop`으로 측정을 멈추고 만지다가 `tof start`로 다시 켜면 된다. 아래 기록은 그 끼어든 줄을 걷어낸 것이다.

| 명령 | 하는 일 | 바탕이 되는 함수 |
|---|---|---|
| `tof` | 지금 설정과 마지막 측정 | — |
| `tof start` / `tof stop` | 측정 켜고 끄기 | `pifVl53l1x_StartRanging()` / `StopRanging()` |
| `tof mode short\|long` | 사거리 1.3m / 4m | `pifVl53l1x_SetDistanceMode()` |
| `tof budget <ms>` | 한 측정에 드는 시간 | `pifVl53l1x_SetTimingBudget()` |
| `tof period <ms>` | 측정 시작 간격 | `pifVl53l1x_SetInterMeasurementPeriod()` |
| `roi <x> <y>` | 쓰는 SPAD 창 크기 | `pifVl53l1x_SetRoi()` |
| `roi centre <spad>` | 그 창의 위치 | `pifVl53l1x_SetRoiCenter()` |
| `window ...` | 어떤 측정만 보고할지 | `pifVl53l1x_SetDistanceThreshold()` |
| `filter signal\|sigma <n>` | 약한 측정을 떨구는 문턱 | `pifVl53l1x_SetSignalThreshold()` / `SetSigmaThreshold()` |
| `cal` | 지금 오프셋과 크로스토크 | `pifVl53l1x_GetOffset()` / `GetXtalk()` |
| `cal offset <mm>` / `cal xtalk <mm>` | 재어서 맞추기 | 아래 |
| `cal set offset\|xtalk <n>` | 재지 않고 바로 써 넣기 | `pifVl53l1x_SetOffset()` / `SetXtalk()` |

장치나 드라이버가 거절하면 이유가 그 자리에 뜬다. 1은 `E_INVALID_PARAM`(장치에 그런 설정이 없다), 10은 `E_TRANSFER_FAILED`(버스가 대답하지 않았다)다.

```
TOF> roi 2 2
  roi refused, error 1
```

### 시야 좁히기

16×16 SPAD 배열 중 일부만 쓰면 시야각이 준다. 좁은 복도나 한 지점만 보고 싶을 때 쓴다.

```
TOF> roi 4 4
  Roi=4x4 SPADs

TOF> roi centre 199
  Centre=199
```

창을 배열 안에서 옮길 수 있으므로, **센서를 돌리지 않고 몇 방향을 번갈아 볼 수 있다.** 한 변은 4~16이고 그 밖은 거절된다.

### 영점과 크로스토크 맞추기

둘 다 ST의 방법 그대로다. **표적을 자로 잰 자리에 두고**, 거기서 나오는 측정 50번을 평균한다. 측정은 보정이 직접 돌린다 — 맞추려는 값을 0으로 되돌리는 동안은 멈춰 두고, 50번을 모으는 동안만 켜고, 끝나면 다시 멈춘다. 그래서 `tof start` 없이 바로 시켜도 되고, 끝난 뒤의 장치는 멈춘 상태다. 명령 자체는 바로 돌아오고 결과는 1~3초 뒤에 로그 줄로 나오므로 그동안 다른 명령을 쳐도 된다.

**영점**은 장치가 읽는 거리와 실제 거리의 차다. ST는 17% 회색 표적을 140mm에 둘 것을 권한다.

```
TOF> cal offset 140

09.902 I Cal: offset against a target at 140mm, 50 measurements
10.915 I Cal: target 140mm, measured 310mm, offset -170mm
10.915 I Cal: Ranging=off
```

(이 기록은 7장의 에뮬레이터에서 뽑은 것이라 "읽힌 거리"가 고정값이다. 실제 센서라면 그 차는 보통 수 mm에서 수십 mm다.)

**크로스토크**는 센서 앞 유리나 아크릴이 되돌려 보내는 빛이다. 그 빛이 거리를 **짧게** 끌어당긴다. 표적을 치우고 재는 것이 아니라(그러면 돌아오는 신호가 없어 측정 자체가 서지 않는다), **크로스토크가 눈에 띌 만큼 먼 자리**에 표적을 두고 재어, 실제 거리와 읽힌 거리의 차이를 신호량과 SPAD 수로 환산한다.

```
TOF> cal xtalk 400

11.609 I Cal: xtalk against a target at 400mm, 50 measurements
12.615 I Cal: target 400mm, measured 310mm, Sig:512/16, xtalk 7187cps
12.615 I Cal: Ranging=off
```

표적을 둘 자리는 덮개를 씌운 채 거리가 눈에 띄게 짧아지기 시작하는 곳으로 잡는다. 읽힌 거리가 실제보다 **길면** 뺄 크로스토크가 없다는 뜻이고 그때는 그렇게 말하고 끝낸다.

둘 다 레지스터가 고정소수점이라 써 넣은 값과 읽어 온 값이 조금 다를 수 있다. 위에서 7187cps를 넣고 다시 읽으면 7185cps다.

```
TOF> cal
  Offset=-170mm Xtalk=7185cps Running=no
```

값만 알고 있다면 재지 않고 바로 넣어도 된다. 전원이 끊기면 둘 다 사라지므로, 쓸 만한 값이 나오면 적어 두었다가 `appSetup()`에 박는 것이 보통이다.

```
TOF> cal set offset -12
  Offset=-12mm Xtalk=0cps
```

도중에 `tof stop`을 하면 하던 보정도 함께 접는다. 기다리다 그만두려면 `cal stop`이고, 그 역시 측정을 끄고 끝낸다. 보정이 돌고 있지 않을 때의 `cal stop`은 아무것도 건드리지 않는다 — 명령줄로 켜 둔 측정은 보정의 것이 아니다.

```
TOF> cal stop
  Dropped, Ranging=off

TOF> cal stop
  Nothing to drop.
```

### 문턱으로 거르기

`window`를 걸면 **장치가** 조건에 맞는 측정만 보고한다. 조건에 안 맞는 측정은 데이터 준비 신호 자체가 안 뜨므로 읽기 태스크까지 오지 않고, `Range:` 줄의 `N`이 그만큼 내려간다. 사람이 지나갈 때만 잡는 식의 쓰임에 맞는다.

```
TOF> window in 100 500
  Window=in Low=100mm High=500mm

TOF> window off
  Window=off Low=0mm High=0mm
```

`below`/`above`는 낮은 쪽/높은 쪽 한 값만 보고, `out`/`in`은 두 값 사이의 바깥/안을 본다. 네 가지 모두 `<low> <high>` 두 값을 받는다.

`filter`는 다른 방향의 거름망이다. 측정을 막는 것이 아니라 **상태를 떨어뜨린다** — 신호가 문턱 아래면 상태 2, 흩어짐이 문턱 위면 상태 1이 되어 `D`를 믿지 말라고 알린다.

```
TOF> filter signal 100
  Signal=100kcps Sigma=0mm

TOF> filter sigma 20
  Signal=100kcps Sigma=20mm
```

장치가 이 둘을 되읽어 주지 않아서, `filter`가 혼자 찍는 값은 **이 예제가 넣은 값**이다. 0은 아직 손대지 않아 설정 블록의 기본값 그대로라는 뜻이다.

### 더 빠르게

버짓을 20ms, 간격을 25ms로 줄이고 `SHORT`로 가면 초당 40번까지 나온다. 대신 사거리가 1.3m로 준다.

```
TOF> tof mode short
  Mode=short Budget=50ms Period=55ms

TOF> tof budget 20
  Mode=short Budget=20ms Period=55ms

TOF> tof period 25
  Mode=short Budget=20ms Period=25ms
```

**모드를 먼저 바꾸는 것이 순서다.** 2장에 적은 대로 모드를 바꾸면 버짓이 다시 쓰이고, 15ms는 `SHORT`에만 있다. `LONG`에서 15ms를 걸어 둔 채 모드를 바꾸려 하면 거절된다.

읽기 태스크의 폴링 주기(`TOF_READ_MS`)는 명령으로 못 바꾼다. 25ms 간격에 10ms 폴링이면 측정 하나에 두세 번 들어가므로 그대로도 따라가지만, 더 조이려면 그 상수를 고쳐야 한다.

### 신호 수집

이것만은 컴파일 시간이다. `pif_conf.h`의 `PIF_COLLECT_SIGNAL`과 `PIF_COLLECT_SIGNAL_VL53L1X`를 켜면 거리와 상태가 VCD로 떨어진다.

### 어떻게 붙어 있나

명령줄 자체는 세 군데다.

| 파일 | 무엇 |
|---|---|
| `pif_conf.h` | `#define PIF_LOG_COMMAND` |
| `port_main.cpp` | `actLogReceiveData()`와 `pifUart_AttachRxTask(..., 50000, NULL)` |
| `app_main.cpp` | `c_cmd_table[]`, 처리 함수들, `pifLog_UseCommand(48, c_cmd_table, "\nTOF> ")` |

수신 태스크를 50ms로 둔 것은 타이핑과 메아리 사이의 지연이 느껴지지 않을 만한 값이어서다(`exTerminal`은 200ms다). 그 태스크가 `TASK_SIZE`를 5에서 6으로 올린 유일한 이유이기도 하다. 명령줄 자체는 로그가 이미 쓰고 있는 태스크에 얹히므로 태스크를 더 쓰지 않는다.

처리 함수는 `p_entry->p_context`로 자기가 다룰 센서를 받는다. 그래서 센서를 두 개 달면 표에 `tof2`를 한 줄 더 쓰고 `&g_vl53l1x_2`를 주면 그만이고, 함수는 그대로다.

명령 처리기 안에서는 **`argv[0]`이 명령 이름이 아니라 첫 번째 인자**이고 `argc`는 인자 개수다. 여기 처리 함수들은 전부 그 규칙을 따른다.

## 7. 검증한 범위

**실제 VL53L1X와 실제 Due로는 시험하지 않았다.** 이 환경에 ARM 툴체인도 보드도 없다.

대신 호스트에서 이렇게 확인했다.

- `app_main.cpp`, `port_main.cpp`, `ex_vl53l1x.cpp`를 `Arduino.h`/`Wire.h` 스텁과 함께 `-Wall -Wextra` 경고 없이 컴파일하고, 위에 적은 pif 소스 12개와 미해결 심볼 없이 링크했다. `USE_I2C_WIRE`를 끈 쪽(`i2c.c` 경로)도 컴파일되는 것을 따로 확인했다.
- 그 스텁의 `Wire`를 pif 시험에 쓰는 **VL53L1X 에뮬레이터**(`pif/test/sensor/vl53l1x_emu.h`)에 물려 예제를 그대로 돌렸다. 4장의 로그가 그 결과다. 설정 블록 91개가 다 나가고, 보정 측정이 한 번 돌고, 읽기 태스크가 초당 17번 측정을 거두고 인터럽트를 지우고, 상태가 바뀔 때만 줄이 뜨는 것을 확인했다.
- 같은 스텁의 `Serial.read()`에 **명령을 대신 쳐 넣어** 6장의 명령을 하나씩 돌렸다. `help`/`tof`/`roi`/`window`/`filter`/`cal` 전부와, 거절되는 인자(`roi 2 2`), 멈춘 장치에서 바로 시켜 스스로 측정을 켜고 끄는 보정, 50번을 모아 끝나는 영점·크로스토크 보정까지다. 6장의 기록은 그 출력에서 사이에 낀 `Range:` 줄만 걷어낸 것이다.
- `pif` 쪽 `test/sensor/test_pif_vl53l1x.c`의 15개 시험(설정, 모델 ID, 부팅 대기, 전송 실패, 측정 시작/정지, 데이터 준비와 인터럽트 극성, 결과 해석, 거리 모드와 버짓, 측정 간격, ROI, 오프셋과 크로스토크, 문턱, 읽기 태스크, 주소 이동)이 모두 통과한다.

에뮬레이터는 레지스터 맵과 명령의 동작을 흉내 낼 뿐, **광학과 타이밍은 흉내 내지 않는다.** 읽히는 거리가 고정값이라 6장의 보정 숫자는 **산술이 맞다는 것까지만** 보여 준다. 실제 거리값, 주변광에 대한 강인함, GPIO1의 엣지 방향은 보드를 보고 맞출 것.
