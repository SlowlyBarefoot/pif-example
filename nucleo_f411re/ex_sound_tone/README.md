# ex_sound_tone

HW-484 사운드 모듈(KY-038으로도 팔린다)을 붙여 **소리의 높이**를 찾는 예제다. 마이크의 아날로그 출력을 TIM3으로 8kHz로 읽어 슬라이딩 DFT에 흘리고, 정해 둔 대역 안에서 가장 센 빈을 골라 그것이 주변보다 충분히 솟아 있으면 "음이 있다"고 알린다. 휘파람을 불면 LD2가 켜지고 그 주파수가 로그에 찍힌다.

대역·hop·검출 문턱은 **터미널에서 바꾼다**(6장). 다시 빌드하지 않고 DTMF 한 음만 보게 좁히거나, 대역을 2kHz까지 넓히거나, 히스테리시스를 꺼 볼 수 있다.

```
app_main.c            evt_change(ON/OFF) / _tone_hz / _power / _floor
      |                     + 명령 테이블 (band, hop, detect, ...)
  PifSoundTone        (pif/include/sound/pif_sound_tone.h)
      |   parent: PifSensor
      |
  PifSdft             (pif/include/filter/pif_sdft.h)  빈 29~72개
      |
  pifSoundTone_sigSamples(samples, count)
      |
port_main.c: TIM3 ISR -> HAL_ADC_GetValue(&hadc1)
      |
HW-484 AO -> PA0
```

소리의 **크기**를 재는 짝은 [arduino_due/ex_sound_level](../../arduino_due/ex_sound_level)이다. 같은 모듈, 같은 AO 한 선인데 보는 것이 다르다.

## 1. 왜 Due가 아니라 Nucleo-F411RE인가

[arduino_due/ex_sound_level](../../arduino_due/ex_sound_level)은 같은 모듈을 Due에 붙였다. 그런데 음높이 쪽은 Due가 아니라 이 보드다. **FPU 때문이다.**

| | Arduino Due | Nucleo-F411RE |
|---|---|---|
| 코어 | Cortex-**M3** | Cortex-**M4F** |
| 클럭 | 84MHz | 84MHz (이 예제들의 설정) |
| 부동소수점 | 소프트웨어 | 하드웨어 (`fpv4-sp-d16`, `-mfloat-abi=hard`) |

슬라이딩 DFT는 샘플 하나가 들어올 때마다 **빈마다** 복소수 회전을 한 번씩 한다. 곱셈 네 번과 덧셈 네댓 번, 전부 `float`다. M4F에서는 VFP 명령 하나가 한 사이클이라 빈 하나가 20~30사이클이고, 29개면 한 샘플에 1,000사이클이 채 안 된다. 8kHz면 샘플 간격이 125µs = 10,500사이클이니 **CPU의 10% 아래**다.

M3에는 그 명령이 없다. 같은 곱셈 하나가 `__aeabi_fmul` 호출로 바뀌어 수십 사이클이 된다. 빈 하나가 300사이클을 넘고, 29개면 한 샘플에 1만 사이클 — Due의 샘플 간격과 거의 같다. **CPU가 통째로 DFT에 들어가고 나머지 태스크가 돌 자리가 없다.** 빈을 줄이거나 표본율을 낮추면 돌기야 하겠지만, 대역이 좁아지면 잡음 바닥을 잴 빈이 남지 않고(3장) 표본율을 낮추면 들을 수 있는 음이 낮아진다.

반대로 `pif_sound_level`은 정수 합과 제곱합이 전부고 `sqrtf`가 윈도마다 한 번뿐이라 M3에서 아무 문제가 없다. **크기는 Due, 높이는 F411RE** — 그래서 두 예제가 다른 보드에 있다.

## 2. 연결

AO 한 선만 쓴다. DO는 쓰지 않는다 — 비교기는 소리가 있는지만 알 뿐 높이를 모른다.

| HW-484 | Nucleo 핀 | 비고 |
|---|---|---|
| + (VCC) | **3V3** (CN6-4) | 5V 금지 |
| G (GND) | GND (CN6-6) | |
| AO | **A0 = PA0** (CN8-1) | ADC1_IN0 |
| DO | 연결하지 않는다 | |

- **VCC는 반드시 3.3V다.** STM32F411의 아날로그 입력은 VDDA(3.3V)까지다. 5V로 돌리면 증폭기 출력이 그대로 올라가 입력 보호 다이오드로 들어간다.
- PA0은 `.ioc`에서 `SOUND_AO`라는 GPIO 라벨을 달고 있어 `main.h`에 `SOUND_AO_Pin` / `SOUND_AO_GPIO_Port`로 나온다. 핀을 옮기려면 CubeMX에서 라벨만 옮기면 된다.
- PA0은 보드의 **B1 사용자 버튼(PC13)과 무관**하다. 헤더에 그대로 나와 있고 다른 기능과 겹치지 않는다.
- 가변저항은 터미널에서 `tone`을 치며 맞춘다(6장). 조용할 때와 소리 낼 때의 `A`가 충분히 벌어지되, 소리를 낼 때도 `A`가 500을 넘지 않는 자리가 좋다 — 넘기 시작하면 증폭기가 포화된다.

## 3. 무엇을 하나

`portSetup()`이 `pifSoundTone`을 세우고 `portToneSampling(ON)`으로 8kHz 타이머를 건다. ISR은 이것뿐이다.

```c
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
	int16_t sample;

	if (htim->Instance != TIM3) return;

	if (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC)) {
		// Reading the data register is what clears EOC.
		sample = (int16_t)HAL_ADC_GetValue(&hadc1);
		pifSoundTone_sigSamples(&g_tone, &sample, 1);
	}
	HAL_ADC_Start(&hadc1);
}
```

**변환을 기다리지 않는다.** 지난 틱에서 시작한 변환이 이미 끝나 있으므로 그것을 읽고, 나가는 길에 다음 변환을 시작한다. ADCCLK가 21MHz(APB2 84MHz / 4)이고 표본 84사이클 + 변환 12사이클 = 96사이클이라 한 번이 4.6µs, 틱 간격 125µs에 한참 못 미친다. `HAL_ADC_PollForConversion()`을 쓰지 않은 이유는 그것이 `HAL_GetTick()`에 기대는데 SysTick과 TIM3의 우선순위가 같으면 영영 돌아오지 않기 때문이다. 여기에는 멈출 수 있는 자리가 없다.

DFT 갱신은 ISR 안에서 일어나고, 봉우리를 찾는 일은 10ms마다 도는 acquire 태스크가 한다.

| | 값 | 왜 |
|---|---|---|
| `TONE_RATE_HZ` | 8000 | 4kHz까지 들린다. TIM3 = 84MHz / 84 / 125 |
| `TONE_WINDOW` | 256 | 32ms어치. 빈 간격 8000/256 = **31.25Hz** |
| `TONE_MIN_HZ`~`TONE_MAX_HZ` | 700~1500 | 시작 대역. 휘파람과 휴대폰 톤 발생기가 드는 범위 |
| `TONE_BIN_CAPACITY` | 72 | 빈 버퍼의 크기. `band` 명령이 넓힐 수 있는 한계로, 약 2.2kHz 폭이다. 시작 대역은 그중 29개를 쓴다 |
| `TONE_THRESHOLD` | 4.0 | 봉우리가 나머지 대역의 평균 전력보다 이 배수만큼 솟아야 음이다 |
| `TONE_RELEASE` | 0.7 | ON인 동안 그 배수가 0.7배로 낮아진다. 흔들리는 휘파람이 깜박이지 않게 |
| `TONE_MIN_AMPLITUDE` | 60 | 바닥이 어떻든 이만큼은 되어야 한다. 12비트 기준 풀스케일이 2047 |

**분해능과 지연은 같은 숫자다.** 윈도를 늘리면 빈이 촘촘해지는 대신 답이 늦다. 256은 31.25Hz / 32ms인데, 봉우리 좌우로 포물선 보간을 하므로 실제로 읽히는 주파수는 그보다 곱게 나온다(5장에서 1000Hz가 999Hz로 읽힌다).

시작 대역을 일부러 넓게 잡았다. **봉우리를 뺀 나머지 빈이 잡음 바닥**이고, 대역이 서너 빈뿐이면 바닥을 잴 것이 남지 않는다. 그렇게 좁힌 경우에는 `TONE_THRESHOLD`가 아예 일을 하지 못하고 `TONE_MIN_AMPLITUDE`가 판정을 도맡는다. `band 697 697`을 치면 바로 그 상태가 되고, 보고 줄의 `Floor`와 `R`이 0으로 떨어지는 것으로 보인다.

RAM은 윈도 `float[256]`이 1KB, 빈 72개가 1,152바이트다. 대역이 쓰지 않는 빈은 RAM만 차지하고 시간은 전혀 쓰지 않는다. **소리 자체는 그 밖에 아무것도 남지 않는다.**

## 4. STM32CubeIDE 프로젝트

`.project`가 필요한 pif 파일(헤더 14개, 소스 14개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`f:/github/pif-example`와 `f:/github/pif`처럼).

1. STM32CubeIDE에서 File → Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. ST-LINK로 굽는다. 로그와 명령줄은 ST-LINK의 가상 COM 포트(USART2, PA2/PA3)로 **115200bps**에 나온다.
3. `ex_sound_tone.ioc`를 열어 재생성해도 된다. TIM3은 PWM이 아니라 **시간 기준(time base)**으로만 설정되어 있고 `NVIC.TIM3_IRQn`이 켜져 있다. ADC1은 채널 0 하나, 12비트, 표본 84사이클이다.
4. `Core/Inc/pif_conf.h`에 `PIF_LOG_COMMAND`가 켜져 있다. 주석 처리하면 명령줄과 명령 테이블이 통째로 빠지고, 대역과 검출은 `app_main.c`가 컴파일해 넣은 값으로 고정된다.

주변장치는 이렇게 나뉜다.

| | 쓰임 |
|---|---|
| TIM2 | 마이크로초 자유 계수기(`actMicros`). 32비트 |
| TIM3 | 8kHz 표본 타이머. 유일한 인터럽트 소스 |
| ADC1 | PA0 하나, 소프트웨어 트리거 |
| USART2 | 로그와 명령줄. ST-LINK VCP |

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_math.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c
pif/source/communication/ pif_uart.c pif_transport.c
pif/source/filter/        pif_sdft.c
pif/source/sensor/        pif_sensor.c
pif/source/sound/         pif_sound_tone.c
```

## 5. 결과 보기

```
****************************************
***            ex_sound_tone         ***
***       Dec  7 2026 15:06:57       ***
****************************************

00.000 I AO=A0 (PA0) Rate=8000Hz Window=256(32ms)
00.000 I Band: 700-1500Hz bins=29/72 res=31.25Hz hop=128
00.000 I Task=5/6 Timer=0/1
00.000 I Type help for the commands
```

1초마다 나오는 보고 줄은 이렇다. 조용한 방이다.

```
01.000 I Band: F:754Hz A:2 Floor:1 R:8 DC:2047 N:30
```

| 항목 | 뜻 |
|---|---|
| `F` | 대역에서 가장 센 빈. 빈 사이를 보간한 값이라 31.25Hz보다 곱다 |
| `A` | 그 전력을, 빈에 딱 맞은 음이라면 가졌을 **진폭**으로 환산한 값. `TONE_MIN_AMPLITUDE`와 같은 단위 |
| `Floor` | 나머지 대역의 평균 전력. 역시 진폭으로 |
| `R` | `A`와 `Floor`의 **전력** 비. `TONE_THRESHOLD`가 보는 값 |
| `DC` | 읽기가 올라앉은 바이어스. DFT 전에 빼낸다 |
| `N` | 지금까지 한 분석 횟수. 멈추면 표본이 끊긴 것이다 |

조용한데도 `R:8`이 `TONE_THRESHOLD` 4.0을 넘는 것에 주의한다. 잡음은 빈마다 고르지 않아서 그중 하나가 평균의 몇 배가 되는 일은 늘 있다. **`A:2`가 `TONE_MIN_AMPLITUDE` 60에 못 미쳐서** 음으로 세지 않는 것이다. 이 숫자를 정하는 법이 여기 있다 — 조용할 때의 `A`와 잡고 싶은 소리의 `A`를 읽고 그 사이에 놓는다. 다 읽었으면 `detect 4.0 0.7 <새 값>`으로 바로 넣어 본다.

1kHz를 들려주면 이렇게 된다.

```
01.233 I Tone: DC:1 S:1 F:999Hz A:195 R:9999
02.000 I Band: F:999Hz A:197 Floor:1 R:9999 DC:2047 N:61
```

`R`은 9999에서 자른 값이다. 깨끗한 음은 봉우리가 바닥보다 네 자릿수 위에 선다. `F:999Hz`는 빈 32(1000Hz)에 보간이 얹힌 값이다.

소리를 줄여 `TONE_MIN_AMPLITUDE` 언저리로 내리면 경계에서 흔들린다.

```
03.100 I Tone: DC:1 S:0 F:1000Hz A:59 R:5749
```

`R`이 5749나 되는데도 꺼진다 — 봉우리는 또렷하지만 진폭이 60에 한 끗 모자란 것이다. 대역을 넓게 쓸 때는 `TONE_THRESHOLD`가, 좁게 쓸 때는 `TONE_MIN_AMPLITUDE`가 판정을 쥔다.

대역 밖의 소리는 잡지 않는다. 400Hz를 진폭 400으로 크게 들려줘도 이렇다.

```
05.000 I Band: F:713Hz A:1 Floor:1 R:4 DC:2042 N:155
```

`DC`가 2047에서 2042로 밀린 것만 보인다. 대역 끝(700Hz)으로 새어 든 것이 `A:1`이다.

**아무것도 안 나온다면** `portSetup()`이나 `appSetup()`이 FALSE를 돌려준 것이다. 그때 `pif_Init()`은 `pif_Exit()`으로 태스크를 전부 지우는데, 로그는 UART 송신 태스크로만 나가므로 쌓인 줄이 끝내 나오지 않는다. 즉 **화면이 비어 있는 것 자체가 설정 실패의 신호**다. `N`이 0에서 멈춰 있다면 TIM3 인터럽트가 오지 않는 것이니 `.ioc`의 NVIC와 `stm32f4xx_it.c`의 `TIM3_IRQHandler`를 본다.

## 6. 터미널에서 바꿔 보기

같은 115200bps 포트가 명령줄이기도 하다. `Tone> ` 프롬프트에 치면 된다.

```
Tone> help
Available commands:
  help - This command
  version - Print version
  task - Print task
  status - Set and print status
	[<switch> <0|1>]
  band - Band searched
	[<min_hz> <max_hz>]
  hop - Samples between analyses
	[<samples>]
  detect - When a peak counts as a tone
	[<threshold> <release> <amplitude>]
  tone - Band report now
  report - The line every second
	[0|1]
  reset - Empty the window and go OFF
```

인자 없이 치면 지금 값을 보여 주고, 인자를 주면 바꾼다. 잘못된 값은 거절하고 그대로 둔다 — 숫자가 아닌 글자가 섞이면 0으로 읽는 대신 오류다.

**먼저 `report 0`을 쳐 둔다.** 1초마다 나오는 보고 줄이 타이핑 위로 지나가기 때문이다. 그 뒤로는 `tone`으로 필요할 때만 읽는다.

### `band` — 대역

```
Tone> band
00.200 I Band: 700-1500Hz bins=29/72 res=31.25Hz hop=128

Tone> band 697 697
00.400 I Band: 697-697Hz bins=4/72 res=31.25Hz hop=128

Tone> band 300 3000
00.600 W Band: 90 bins, the buffer holds 72

Tone> band 100 4000
00.800 W Band: out of range, 0 to 3999Hz
```

대역은 **인스턴스를 다시 만들어** 바꾼다. 빈이 곧 대역이기 때문이다. `app_main.c`의 `_setBand()`가 하는 일이 그 순서다 — 샘플링 인터럽트를 끄고(`portToneSampling(OFF)`), `pifSoundTone_Init()`을 다시 부르고, 검출 설정과 hop과 변경 이벤트를 도로 붙이고, 다시 켠다. acquire 태스크는 태스크 매니저에 살면서 이쪽을 가리키므로 건드릴 필요가 없다.

`band 697 697`은 **빈 하나와 그 양쪽 어깨**다. DTMF의 한 행 주파수처럼 지켜볼 음이 정해져 있을 때의 모양이고, 29개짜리 대역의 1/7 값에 일이 끝난다. 다만 두 가지가 따라온다.

- `Floor`와 `R`이 **0**이 된다. 봉우리와 어깨를 빼고 나면 평균 낼 빈이 남지 않는다. 판정은 전적으로 `TONE_MIN_AMPLITUDE`가 한다.
- `F`가 **빈 중심으로 딱 떨어진다**. 포물선 보간은 봉우리 양옆에 쓸 수 있는 빈이 있어야 하는데 그것이 없다. `band 697 697`에서 697Hz를 들려주면 `F:687Hz`(= 22번 빈)라고 나온다. 어느 음인지는 맞지만 몇 Hz인지는 빈 간격만큼 거칠다.

**`band 0 ...`은 피한다.** 0Hz부터 잡으면 DC 치맛자락이 대역 안으로 들어온다. 모듈이 DC를 빼는 방식은 윈도 길이짜리 one-pole이라 첫 빈(31.25Hz) 아래에서만 깨끗한데, 대역이 거기까지 내려오면 밴드를 바꾼 직후 100ms 남짓 동안 그 자리에 큰 봉우리가 서고 가짜 ON이 한 번 난다.

```
Tone> band 0 2000
04.500 I Band: 0-2000Hz bins=66/72 res=31.25Hz hop=32
04.535 I Tone: DC:9 S:1 F:31Hz A:1139 R:9999      <- DC가 자리잡기 전의 과도 현상
04.635 I Tone: DC:9 S:0 F:31Hz A:50 R:9999
```

대역의 아래 끝은 빈 서너 개(100Hz쯤) 위에 두는 것이 좋다. `band 100 2000`은 빈 64개로 폭이 거의 같은데 이 과도 현상이 없다.

### `hop` — 분석 주기

```
Tone> hop
03.500 I Hop: 128 samples (16.00ms, task every 10ms)

Tone> hop 32
03.700 I Hop: 32 samples (4.00ms, task every 10ms)
```

DFT는 어차피 샘플마다 최신이고, hop은 **봉우리를 언제 찾느냐**일 뿐이다. 짧게 하면 답이 빨라지고 드는 비용은 탐색뿐이다. 다만 탐색을 실제로 돌리는 것은 10ms짜리 acquire 태스크라서, **80샘플(10ms) 아래로 내려가면 더 빨라지지 않는다.** 괄호 안에 둘을 나란히 찍어 두는 이유가 그것이다.

### `detect` — 언제 음으로 치나

```
Tone> detect
02.500 I Detect: threshold=4.00 release=0.70 amplitude=60

Tone> detect 4.0 1.0 0
02.700 I Detect: threshold=4.00 release=1.00 amplitude=0

Tone> detect 0.5 0.7 60
  (거절. threshold는 1보다 커야 한다)
```

`release 1.0`은 히스테리시스를 없앤다. `amplitude 0`은 진폭 시험을 없앤다. **둘 다 끄고 조용한 방에 두면** 5장에서 말한 `R:8`짜리 잡음 봉우리가 그대로 ON이 되는 것을 볼 수 있다 — 왜 `TONE_MIN_AMPLITUDE`가 있는지가 그 한 줄로 보인다.

### `tone`, `report`, `reset`, `task`

```
Tone> tone
02.100 I Band: F:687Hz A:186 Floor:0 R:0 DC:2046 N:29

Tone> report 0
06.100 I Report: off

Tone> reset
01.600 I Reset

Tone> task
Task count: 5, Load: 0% (us)
  ID Name       M Pa     Period
  11 Report     P  0    1000000
  10 Tone       P  0      10000
   7 Log        E  1          -
   4 UartTx     P  0       1000
   3 UartRx     P  0     200000
```

`reset`은 윈도를 비우고 상태를 OFF로 되돌린다. 변경 이벤트는 부르지 않으므로 로그가 지저분해지지 않고, DFT 윈도가 다시 찰 때까지 32ms 동안은 아무것도 보고하지 않는다.

`task`로 `Tone` 태스크의 부하를 본다. `pif_conf.h`의 `PIF_USE_TASK_STATISTICS`를 켜면 실행 시간까지 나오므로, 대역을 넓혔을 때 ISR이 아니라 **탐색**이 얼마나 비싸지는지를 실제로 잴 수 있다.

## 7. 더 해 볼 것

6장으로 되는 것 말고 남은 것들이다.

- **DTMF 두 음 동시에.** `band 697 1633`이면 34개 빈으로 DTMF 전 대역이 들어오지만, `pifSoundTone`은 **가장 센 봉우리 하나만** 보고한다. 행과 열을 함께 읽으려면 검출기가 둘 있어야 한다 — 행(697~941Hz, 12빈)과 열(1209~1633Hz, 18빈)을 각각 `PifSoundTone`으로 두거나, `pif_sdft`를 직접 써서 여덟 음의 빈만 두고 전력을 손수 비교한다. `pifSdft_Init()`은 시작 빈과 개수를 받으므로 한 인스턴스는 연속한 구간 하나다.
- **표본율과 윈도.** `TONE_RATE_HZ`와 `TONE_WINDOW`는 컴파일 시간 값이다. TIM3의 `Period`(지금 125-1)와 함께 바꾼다. 윈도를 512로 하면 분해능이 15.6Hz가 되는 대신 답이 64ms로 늦고 RAM이 1KB 더 든다.
- **`PIF_COLLECT_SIGNAL_SOUND_TONE`.** `pif_conf.h`에서 `PIF_COLLECT_SIGNAL`과 함께 켜면 주파수·전력·상태가 VCD로 떨어진다. 파형으로 보면 `release`가 무엇을 하는지가 한눈에 보인다.
- **ADC를 DMA로.** TIM3이 ADC를 직접 트리거하게 하고 DMA로 받으면 ISR이 사라진다. 반 채움 콜백에서 `sigSamples()`에 묶음을 넘기면 된다 — 모듈은 묶음 크기를 따지지 않으므로 응용 코드는 그대로다.

## 8. 검증한 범위

**실제 HW-484와 실제 보드로는 시험하지 않았다.** 이 환경에 ST의 툴체인이 없다.

대신 이렇게 확인했다.

- `port_main.c`, `app_main.c`, `main.c`, `stm32f4xx_it.c`, `stm32f4xx_hal_msp.c` 다섯 파일을 **Cortex-M4 대상으로 교차 컴파일**했다(`zig cc -target thumb-freestanding-eabihf -mcpu=cortex_m4`). 이 프로젝트가 가진 HAL/CMSIS 헤더와 실제 pif 헤더를 그대로 썼고 `-Wall -Wextra`에 경고가 없다(명령 테이블이 `p_context`를 생략해서 나는 `-Wmissing-field-initializers`만 뺀다. 헤더가 그렇게 써도 된다고 적어 둔 것이고, 저장소의 다른 예제도 그렇게 쓴다). libc는 쓰지 않는 선언만 가진 스텁으로 대신했으므로 **링크가 끝까지 되는 것까지는 확인하지 못했다.**
- `app_main.c`를 **호스트에서 실제로 돌렸다.** `port_main.c` 자리에 HAL 없는 가짜 포트를 넣고 UART를 stdout에 붙인 다음, 8kHz 합성 신호를 먹이면서 태스크 루프를 돌리고 명령 테이블의 처리기를 그대로 불렀다. 6장의 출력이 전부 그 결과다. `band`/`hop`/`detect`/`report`가 값을 바꾸는 것, 잘못된 인자를 거절하는 것(`band 700 abc`, `hop 0`, `hop 999`, `detect 0.5 0.7 60`, `report 2`), `band` 뒤에도 변경 이벤트와 검출 설정이 살아 있는 것, 1빈 대역에서 `Floor`와 `R`이 0이 되는 것, `band 0 2000`의 DC 과도 현상까지 거기서 나왔다.
- 이 예제와 똑같은 설정(8kHz, 윈도 256, 700~1500Hz, 문턱 4.0/0.7/60)으로 `pifSoundTone`에 합성 신호를 따로 먹여 5장의 숫자를 얻었다. 무음+잡음, 진폭 200의 1kHz, 진폭 60의 1kHz, 다시 무음, 대역 밖 400Hz 순이다.
- `pif` 쪽 `test_pif_sound_tone.c`의 10개 시험이 모두 통과한다.

1장의 사이클 수는 두 코어의 명령 집합에서 민 추정이고 실측이 아니다. 배선과 가변저항 위치는 보드를 보고 맞출 것.
