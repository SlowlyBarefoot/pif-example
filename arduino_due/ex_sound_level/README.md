# ex_sound_level

HW-484 사운드 모듈(KY-038으로도 팔린다)을 붙여 **소리의 크기**를 재는 예제다. 마이크의 아날로그 출력을 타이머 인터럽트로 4kHz로 읽어 20ms마다 RMS를 내고, 그 위에 어택/릴리스 포락선을 씌워 문턱을 넘으면 이벤트로 알린다.

핵심은 `pif_sound_level`이 **소리를 저장하지 않는다**는 것이다. 응용은 샘플 묶음을 넣어 주기만 하고, 모듈은 그것을 합(sum)과 제곱합(sum of squares)으로 접어 버린다. 그래서 RAM이 윈도 길이와 무관하게 100바이트 남짓이고, 결과는 `PifSensor`의 ON/OFF 상태로 나온다 — 스위치나 적외선 센서와 똑같은 모양이다.

문턱과 포락선은 **터미널에서 바꾼다**(5장). HW-484의 이득은 가변저항이 정하는 값이라 미리 알 수 없으므로, 보고 줄을 읽고 그 자리에서 문턱을 넣어 보는 것이 유일하게 맞는 방법이다.

```
app_main.cpp          evt_change(ON/OFF) / _level / _rms / _peak
      |                     + 명령 테이블 (threshold, envelope, ...)
  PifSoundLevel       (pif/include/sound/pif_sound_level.h)
      |   parent: PifSensor
      |
  pifSoundLevel_sigSamples(samples, count)
      |
port_main.cpp: Timer3 ISR -> analogRead(A0)
      |
HW-484 AO
```

모듈의 **DO**(비교기 출력)도 함께 읽어 로그에 찍는다. 보드에 달린 가변저항이 문턱인 1비트짜리 검출기라, 같은 소리를 두 가지 방법으로 본 결과를 나란히 볼 수 있다.

## 1. 연결

**VCC는 반드시 3.3V다.** Due는 5V를 견디지 못하는데, HW-484를 5V로 돌리면 증폭기 출력이 최대 5V까지 아날로그 입력에 그대로 올라간다. 3.3V에서는 마이크가 조용해지므로 가변저항을 그만큼 올려 보정한다. 꼭 5V로 돌려야 한다면 AO에는 분압기를, DO에도 분압기나 레벨 시프터를 넣어야 한다.

| HW-484 | Due 핀 | 비고 |
|---|---|---|
| + (VCC) | **3.3V** | 5V 금지 |
| G (GND) | GND | |
| AO | **A0** | 증폭기 출력. 이 예제가 재는 신호 |
| DO | **22** | LM393 비교기 출력. 가변저항이 문턱 |

- 핀은 `port_main.cpp`의 `PIN_SOUND_AO`, `PIN_SOUND_DO`다.
- DO가 소리가 있을 때 LOW인지 HIGH인지는 보드마다 다르다. 이 예제는 판단하지 않고 읽은 값을 그대로 찍는다.
- 보드 위의 LED 두 개 중 하나는 전원, 하나는 DO다. 가변저항을 돌려 **조용할 때 DO LED가 막 꺼지는 지점**에 두는 것이 보통의 조정법이다. 터미널이 있으면 `level`의 `P`를 보고 맞추는 쪽이 낫다(5장).
- 마이크는 일렉트릿이라 바람과 진동에 약하다. 책상을 두드리는 소리가 말소리보다 크게 잡히는 것이 정상이다.

## 2. 무엇을 하나

`portSetup()`이 ADC를 12비트로 올리고 `pifSoundLevel`을 세운 다음 Timer3을 4kHz로 건다. 그 ISR이 하는 일은 `analogRead()` 한 번과 `pifSoundLevel_sigSamples()` 한 번뿐이다.

```c
static void _isrSample()
{
	int16_t sample = (int16_t)analogRead(PIN_SOUND_AO);

	pifSoundLevel_sigSamples(&g_sound, &sample, 1);
}
```

샘플 하나를 "길이 1인 묶음"으로 넘긴다. DMA로 버퍼를 채우는 보드라면 방금 찬 절반을 통째로 넘기면 된다 — 모듈은 윈도가 찰 때까지 합을 쌓을 뿐이라 묶음 크기를 따지지 않는다.

`sigSamples()`는 ISR에서, 실제 계산은 태스크에서 일어난다. 80개가 차면 모듈이 `__window_ready`를 올리고, 10ms마다 도는 acquire 태스크가 그것을 집어 RMS와 포락선과 상태를 계산한다. 태스크가 늦어 윈도가 덮이면 `_drop_count`가 올라가고 로그에 `DROP`이 뜬다.

| | 값 | 왜 |
|---|---|---|
| `SOUND_RATE_HZ` | 4000 | `analogRead()`가 한계다. 소리의 **에너지**만 재므로 2kHz 위가 접혀 들어와도 그 에너지에 그대로 들어간다 |
| `SOUND_WINDOW` | 80 | 20ms마다 한 값 |
| `SOUND_FULL_SCALE` | 2047 | 12비트 읽기가 바이어스(약 2048) 둘레로 ±2047 흔들린다. dB의 기준 |
| `SOUND_ACQUIRE_US` | 10000 | 윈도 하나에 두 번. 윈도가 기다리는 일이 없다 |
| `SOUND_ATTACK_MS` | 20 | 박수를 놓치지 않을 만큼 짧게. `envelope` 명령이 바꾼다 |
| `SOUND_RELEASE_MS` | 250 | 말소리나 노크의 빈틈에 상태가 꺼졌다 켜지지 않을 만큼 길게 |
| `SOUND_ON_DB` / `SOUND_OFF_DB` | -300 / -360 | 0.1dB 단위. 풀스케일 대비 -30.0dB에서 켜지고 -36.0dB에서 꺼진다. `threshold` 명령이 바꾼다 |

문턱을 dB로 적은 이유가 있다. HW-484의 이득은 가변저항이 정하는 값이라 미리 알 수 없다. **조용할 때와 잡고 싶은 소리가 날 때 4장의 보고 줄을 읽고, 그 사이에 이 두 숫자를 놓으면 된다.** `pifSoundLevel_FromDb()`가 그것을 진폭으로 바꿔 모듈에 넣는다. 다시 빌드할 것 없이 `threshold -30.0 -36.0`이라고 치면 된다.

## 3. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 11개, 소스 11개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`f:/github/pif-example`와 `f:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. 라이브러리 **DueTimer 1.4.7**이 필요하다. `.project`가 `ECLIPSE_HOME/arduinoPlugin/libraries/DueTimer/1.4.7`을 링크하므로 Sloeber의 라이브러리 관리자에서 설치되어 있어야 한다. 같은 폴더의 `exServoMotor`, `exTimer2`와 같은 라이브러리다.
4. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, `libraries/DueTimer`, `../../../pif/include`.
5. `pif_conf.h`에 `PIF_LOG_COMMAND`가 켜져 있다. 주석 처리하면 명령줄과 명령 테이블이 통째로 빠지고, 문턱과 포락선은 `app_main.cpp`가 컴파일해 넣은 값으로 고정된다.

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_math.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c
pif/source/communication/ pif_uart.c pif_transport.c
pif/source/sensor/        pif_sensor.c
pif/source/sound/         pif_sound_level.c
```

타이머 매니저(`pif_timer*.c`)는 들어 있지 않다. 이 예제는 주기 태스크만 쓴다.

명령줄 때문에 포트 쪽이 둘 달라졌다.

- `pifUart_AttachRxTask()`와 `act_receive_data`가 생겼다. 200ms마다 `Serial.read()`를 긁어 pif의 명령줄에 넘긴다. 수신 링 버퍼는 따로 잡지 않는다 — 코어의 버퍼에서 바로 읽어 가기 때문이다.
- `pifLog_AttachUart()`의 송신 버퍼가 256에서 **512**로 늘었다. 이 예제에는 로그 버퍼가 없어 출력이 곧장 이 버퍼로 들어가는데, `appSetup()`의 배너가 약 360바이트이고 그 전부가 태스크 루프가 돌기 전에 쓰이기 때문이다. 256으로 두면 배너의 뒷부분이 조용히 잘린다.

## 4. 결과 보기

Programming 포트를 115200bps로 연다. 보드의 **L LED는 하트비트가 아니라 검출 상태**다 — 살아 있다는 신호는 1초마다 나오는 보고 줄이 한다.

```
****************************************
***           ex_sound_level         ***
***       Dec  7 2026 15:32:52       ***
****************************************

00.000 I Rate=4000Hz Window=80(20ms) FullScale=2047
00.000 I Threshold: on=-30.0dB off=-36.0dB (65 / 32)
00.000 I Envelope: attack=20ms release=250ms
00.000 I Task=5/7
00.000 I Type help for the commands
```

괄호 안의 `65 / 32`가 -30.0dB와 -36.0dB를 진폭으로 바꾼 값이다. 풀스케일 2047의 1/31과 1/64쯤 된다.

1초마다 나오는 보고 줄은 이렇다.

```
01.000 I Level: L:6(-50.7dB) RMS:6 P:10 DC:2049 S:0 DO:1
```

| 항목 | 뜻 |
|---|---|
| `L` | 문턱이 보는 포락선. 괄호 안은 풀스케일 대비 dB |
| `RMS` | 포락선을 거치기 전, 마지막 윈도 하나의 RMS |
| `P` | 마지막 윈도가 바이어스에서 가장 멀리 간 거리 |
| `DC` | 증폭기의 바이어스. 12비트에서 2048 근처 |
| `S` | 지금의 ON/OFF 상태 |
| `DO` | HW-484 비교기의 출력. 비교용 |
| `CLIP` | 그 윈도가 풀스케일에 닿았다. 가변저항을 낮춘다 |
| `DROP` | acquire 태스크가 늦어 윈도를 놓쳤다 |

소리를 내면 상태가 바뀌는 줄이 끼어든다.

```
01.213 I Sound: DC:1 S:1 L:136(-23.6dB) P:311
02.000 I Level: L:213(-19.7dB) RMS:212 P:309 DC:2046 S:1 DO:0
```

손뼉을 치면 이렇게 된다. 릴리스가 250ms라 상태가 금방 꺼지지 않고 서서히 내려온다.

```
03.000 I Level: L:1447(-3.0dB) RMS:1447 P:2058 DC:2048 S:1 DO:0 CLIP
04.180 I Sound: DC:1 S:0 L:30(-36.7dB) P:10
05.000 I Level: L:7(-49.3dB) RMS:6 P:10 DC:2047 S:0 DO:1
```

위 숫자들은 호스트에서 합성 신호로 돌려 얻은 것이다(6장). 실제 방에서는 `DC`가 2048에서 수십 떨어져 있고 조용할 때의 `L`도 더 클 것이다 — 그래서 문턱을 **읽고 나서** 정하라는 것이다.

**아무것도 안 나오고 LED도 안 깜박인다면** `portSetup()`이나 `appSetup()`이 FALSE를 돌려준 것이다. 그때 `pif_Init()`은 `pif_Exit()`으로 태스크를 전부 지우는데, 로그는 UART 송신 태스크로만 나가므로 쌓인 줄이 끝내 나오지 않는다. 즉 **화면이 비어 있는 것 자체가 설정 실패의 신호**다.

## 5. 터미널에서 바꿔 보기

같은 115200bps 포트가 명령줄이기도 하다. `Sound> ` 프롬프트에 치면 된다.

```
Sound> help
Available commands:
  help - This command
  version - Print version
  task - Print task
  status - Set and print status
	[<switch> <0|1>]
  threshold - Where the state turns over
	[<on_db> <off_db>]
  envelope - How fast the level follows
	[<attack_ms> <release_ms>]
  level - Loudness now
  report - The line every second
	[0|1]
  reset - Forget the window and go OFF
```

인자 없이 치면 지금 값을 보여 주고, 인자를 주면 바꾼다. 잘못된 값은 거절하고 그대로 둔다.

**먼저 `report 0`을 쳐 둔다.** 1초마다 나오는 보고 줄이 타이핑 위로 지나가기 때문이다. 그 뒤로는 `level`로 필요할 때만 읽는다.

### `threshold` — 어디서 상태가 뒤집히나

```
Sound> threshold
02.806 I Threshold: on=-30.0dB off=-36.0dB (65 / 32 of 2047)

Sound> threshold -20.0 -26.0
03.209 I Threshold: on=-20.0dB off=-26.0dB (205 / 103 of 2047)

Sound> threshold -45.5 -50.0
03.613 I Threshold: on=-45.5dB off=-50.0dB (11 / 6 of 2047)

Sound> threshold -36.0 -30.0
Invalid arguments!
```

풀스케일 대비 데시벨이다. 보고 줄의 괄호 안과 같은 단위이므로, **읽은 값을 그대로 치면 된다.** 괄호에 그것이 진폭으로 얼마인지가 함께 나온다. `pifSoundLevel_SetThreshold()`가 받는 것이 그 진폭이고, 이 명령이 `pifSoundLevel_FromDb()`로 바꿔 넘긴다.

- `on`이 `off`보다 아래면 거절한다. 모듈이 `low > high`를 받지 않는다.
- 둘을 같게 하면 히스테리시스가 없어진다. 문턱 언저리의 소리에 상태가 떠는 것을 보려면 그렇게 해 본다.
- 양수는 거절한다. 풀스케일보다 큰 소리는 없다.

**이벤트를 아예 끄는 명령은 없다.** `pifSoundLevel`은 `pifSoundLevel_SetThreshold()`를 한 번 부르고 나면 "문턱 없음"으로 돌아가는 길이 없다(`__threshold_set`이 다시 내려가지 않는다). 이벤트 없이 `_level`만 읽는 계기로 쓰려면 `appSetup()`에서 그 함수를 **처음부터 부르지 않으면** 된다. 터미널에서 가장 가까운 흉내는 `threshold 0.0 0.0`으로 문턱을 풀스케일에 올려 두는 것이다.

### `envelope` — 얼마나 빨리 따라가나

```
Sound> envelope
09.456 I Envelope: attack=20ms release=250ms

Sound> envelope 0 0
09.859 I Envelope: attack=0ms release=0ms

Sound> envelope 5 1000
10.263 I Envelope: attack=5ms release=1000ms
```

지연이 아니라 **시간 상수**다. 포락선이 한 상수 동안 목표까지 2/3쯤 간다.

- `envelope 0 0`이면 포락선이 없어지고 `L`이 `RMS`를 그대로 따라간다. **빈틈이 있는 소리에서 그 차이가 드러난다.** 60ms 소리와 60ms 침묵을 세 번 되풀이해 보면 기본값(20/250ms)에서는 `Sound:` 줄이 ON 한 번 OFF 한 번인데, `envelope 0 0`에서는 ON과 OFF가 세 번씩 난다. 포락선이 왜 있는지가 그 여섯 줄로 보인다.
- 끊김 없는 소리라면 `envelope 0 0`도 ON/OFF가 한 번씩이다. 대신 OFF가 소리 그친 자리에서 바로 나고, 기본값에서는 0.4초쯤 뒤에 난다.
- `envelope 5 1000`이면 반대다. 소리가 그친 뒤로도 1초 넘게 ON이 유지된다. VOX가 이 모양이다.

### `level`, `report`, `reset`, `task`

```
Sound> level
07.443 I Level: L:25(-38.3dB) RMS:3 P:5 DC:2047 S:1 DO:1

Sound> report 0
11.876 I Report: off

Sound> reset
06.839 I Reset

Sound> task
Task count: 5, Load: 0% (us)
  ID Name       M Pa     Period
   8 Report     P  0    1000000
   7 Sound      P  0      10000
   4 Log        E  1          -
   3 UartRx     P  0     200000
   2 UartTx     E  0          -
```

`reset`은 채우던 윈도와 포락선을 잊고 상태를 OFF로 되돌린다. 변경 이벤트는 부르지 않으므로 로그가 지저분해지지 않고, `DROP` 표시도 함께 지워진다. 문턱을 바꾼 뒤 깨끗한 상태에서 다시 보려면 `threshold ...` 다음에 `reset`을 친다.

**가변저항은 이 순서로 맞춘다.** `report 0` → 잡고 싶은 소리를 내며 `level`을 몇 번 쳐서 `P`가 `CLIP` 없이 1000 근처까지 오르도록 돌린다 → 조용할 때와 소리 낼 때의 `L`을 괄호 안 dB로 읽는다 → 그 사이에 `threshold <큰 쪽> <작은 쪽>`을 넣는다 → `reset`.

## 6. 더 해 볼 것

- `SOUND_RATE_HZ`를 올리려면 `analogRead()`를 버려야 한다. SAM3X8E의 ADC를 free running으로 돌려 `ADC->ADC_CDR`을 읽으면 레지스터 한 번이고, 여유가 몇 배 생긴다. DMA(PDC)로 버퍼를 채우고 절반씩 `sigSamples()`에 넘기면 인터럽트 횟수도 줄어든다.
- 음높이를 알고 싶다면 이 모듈이 아니라 `pif_sound_tone`이다. 다만 **Due에는 맞지 않는다** — 슬라이딩 DFT는 부동소수점이 많고 Cortex-M3에는 FPU가 없다. Nucleo-F411RE용 [nucleo_f411re/ex_sound_tone](../../nucleo_f411re/ex_sound_tone)이 그 예제다.
- `pif_conf.h`의 `PIF_COLLECT_SIGNAL_SOUND_LEVEL`을 켜면 포락선과 상태가 VCD로 떨어진다. `envelope`을 바꿔 가며 떠 보면 어택과 릴리스가 파형으로 보인다.
- `PIF_USE_TASK_STATISTICS`를 켜면 `task`가 실행 시간까지 찍는다. `SOUND_RATE_HZ`를 올렸을 때 ISR이 아니라 **acquire 태스크**가 얼마나 비싸지는지를 잴 수 있다.

## 7. 검증한 범위

**실제 HW-484와 실제 Due로는 시험하지 않았다.** 이 환경에 ARM 툴체인이 없다.

대신 호스트에서 이렇게 확인했다.

- `app_main.cpp`, `port_main.cpp`, `ex_sound_level.cpp`를 `Arduino.h`/`DueTimer.h` 스텁과 함께 `-Wall -Wextra` 경고 없이 컴파일하고, 위에 적은 pif 소스 11개와 미해결 심볼 없이 링크했다(명령 테이블이 `p_context`를 생략해서 나는 `-Wmissing-field-initializers`만 뺀다. 헤더가 그렇게 써도 된다고 적어 둔 것이고, 저장소의 다른 예제도 그렇게 쓴다).
- **명령줄을 실제 수신 경로로 돌렸다.** 스텁의 `Serial.read()`에 명령 문자열을 한 바이트씩 물려 놓고 태스크 루프를 돌렸으므로, `pifUart`의 수신 태스크와 `pifLog`의 줄 편집기와 명령 처리기를 사람이 치는 것과 같은 길로 지나간다. 5장의 출력이 전부 그 결과다 — `Invalid arguments!`와 `Too few arguments!`와 `Not defined command!`도 pif가 낸 것이다.
- 거절 경로를 확인했다: `threshold -36.0 -30.0`(순서 뒤집힘), `threshold 3.0 -30.0`(양수), `threshold -30.0`(인자 부족), `threshold -30.0 abc`(숫자 아님), `envelope -1 250`, `envelope 20`, `report 2`, 없는 명령.
- **바꾼 문턱이 실제로 쓰이는 것**을 확인했다. 진폭 40짜리 소리에 대해 `threshold -45.0 -50.0`(on=12)이면 `S:1`, `threshold -20.0 -26.0`(on=205)이면 같은 소리에 `S:0`이다.
- **바꾼 포락선도 그렇다.** 60ms 소리와 60ms 침묵을 세 번 되풀이한 입력에 대해 `envelope 20 250`은 `Sound:` 줄을 두 줄(ON, OFF) 내고 `envelope 0 0`은 여섯 줄을 낸다. 5장의 그 설명이 이 측정이다.
- 이 예제와 똑같은 설정(4kHz, 윈도 80, 풀스케일 2047, 어택 20ms, 릴리스 250ms, -30.0/-36.0dB)으로 `pifSoundLevel`에 합성 신호를 따로 먹여 4장의 숫자를 얻었다. 무음+잡음, 진폭 300의 1kHz, 풀스케일 박수, 다시 무음 순이다. ON/OFF가 의도한 자리에서 일어나고, 풀스케일에서 `CLIP`이 서고, 릴리스가 약 1초에 걸쳐 내려오는 것을 확인했다.
- `pif` 쪽 `test/sound/test_pif_sound_level.c`의 10개 시험(사인의 RMS, DC 제거, 블록 누적, 포락선, 문턱 이벤트, 클립, 드롭, dB 변환, 초기 상태, 잘못된 인자)이 모두 통과한다.

배선과 가변저항 위치는 보드를 보고 맞출 것.
