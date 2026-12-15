# ex_dht11

KY-015(DHT11) 모듈로 **기온과 습도**를 2초마다 읽어 로그로 찍는 예제다.

핵심은 **이 센서를 pif 모듈로 다룰 수 없다**는 것이다. DHT11의 1-wire는 비트값이 HIGH 펄스
길이 26us와 70us의 차이다. 태스크를 한 번 돌고 오는 데 드는 시간이 26us보다 훨씬 크므로, 이
구분을 협조적 스케줄러 위에서 할 방법이 없다. 그래서 pif에는 DHT 모듈이 없고, 비트뱅잉은
포트 계층에 있다. 이 예제가 보여 주는 것은 **그런 센서를 pif의 태스크 안에 어떻게 끼워
넣는가**다.

```
app_main.cpp     _taskDht11()  —  2초마다, 한 측정을 두 번의 실행으로 쪼갠다
      |              START: 라인을 LOW로 끌고 20ms를 스케줄러에 넘긴다
      |              READ : 40비트를 받아 체크섬·범위를 보고 로그로 찍는다
      |
app_port.h       portDht11Start() / portDht11Read()
      |
port_main.cpp    PINH & _BV(PH6) 비트뱅잉. 약 5ms, 그 동안만 인터럽트 차단
      |
KY-015 S (D9)
```

## 1. 연결

| KY-015 | Mega 핀 | 비고 |
|---|---|---|
| S | **D9** | 데이터. 모듈에 10k 풀업이 있어 외부 저항이 필요 없다 |
| 중앙 (+) | 5V | DHT11은 3.3~5.5V로 동작한다. Mega에서는 5V가 자연스럽다 |
| − | GND | |

핀을 바꿀 때는 `port_main.cpp`의 **두 곳을 같이** 고쳐야 한다. `PIN_DHT11_DATA`(pinMode와
digitalWrite용)와 `DHT11_LEVEL()`(레벨 읽기용)이다. 하나만 고치면 컴파일은 통과하고 런타임에
움직이지 않는 핀을 읽어 모든 프레임이 실패한다 — 추적하기 고약한 종류의 실수다.

| Mega 핀 | 포트 | | Mega 핀 | 포트 |
|---|---|---|---|---|
| D2 | PE4 | | D10 | PB4 |
| D3 | PE5 | | D13 | PB7 (L LED) |
| D9 | **PH6** | | D22 | PA0 |

Nano로 옮긴다면 같은 D9가 **PB1**이다. `DHT11_LEVEL()`에 `digitalRead()`를 쓰지 않는 이유는 한
번에 4us 가까이 걸려 26us와 70us를 가르기에 너무 느리기 때문이다.

## 2. 무엇을 하나

측정 하나가 태스크의 **두 번의 실행**으로 나뉜다.

```c
switch (s_step) {
case DHT11_STEP_START:
    portDht11Start();                       // 라인만 LOW로 끌고 즉시 반환
    s_step = DHT11_STEP_READ;
    return DHT11_START_LOW_MS * 1000UL;     // 이번 한 번만 20ms 뒤에 깨워 달라

case DHT11_STEP_READ:
    s_step = DHT11_STEP_START;
    portDht11Read(data);                    // 40비트, 약 5ms
    ...
    return 0;                               // 기본 주기(2초)로 돌아간다
}
```

TM_PERIOD 태스크가 돌려주는 값은 **다음 한 번의 릴리스에만** 적용되고, 0을 돌려주면 기본
주기로 돌아간다(`pif_task.h`). 시작 펄스의 18ms를 `delay()`로 잡지 않고 스케줄러에 넘기는
방법이 이것이다. 그 20ms 동안 LED 하트비트와 로그 송신은 평소대로 돈다.

반면 **40비트 구간은 쪼갤 수 없다.** 그래서 `portDht11Read()`는 그 구간만 인터럽트를 막는다.

| | 값 | 왜 |
|---|---|---|
| `DHT11_PERIOD_MS` | 2000 | 데이터시트의 최소 간격이 1초, 표준 샘플링 주기가 2초다. 더 짧으면 체크섬이 깨지기 시작한다 |
| `DHT11_START_LOW_MS` | 20 | 시작 펄스는 18ms 이상 LOW여야 한다 |
| `DHT11_WAIT_LIMIT` | 2000 | 레벨 대기 루프의 상한. 핀에 센서가 없으면 여기서 빠져나온다 |
| `DHT11_RH_MAX` / `TEMP_X10_MIN` / `MAX` | 100 / −200 / 800 | 사양은 0~50도, 20~90%다. **체크섬이 맞아도 엉뚱한 값이 나오는 경우가 있어** 그 둘레로 여유를 둔 범위를 벗어나면 잡음으로 버린다 |
| `TASK_SIZE` | 3 | DHT11 읽기, LED, UART 송신. `pifLog_AttachUart()`는 태스크를 만들지 않는다 — 로그 버퍼도 `PIF_LOG_COMMAND`도 없으면 줄이 송신 버퍼로 바로 들어간다 |

### 왜 micros()를 쓰지 않나

인터럽트를 막은 동안에는 Timer0 오버플로 카운터가 갱신되지 않아 `micros()`가 오버플로를
건너뛰면서 엉뚱한 값을 준다. 그래서 **루프 횟수를 센다.**

```c
low  = _dht11Wait(FALSE);     // 비트 앞의 LOW 50us
high = _dht11Wait(TRUE);      // '0'이면 26~28us, '1'이면 70us
value <<= 1;
if (high > low) value |= 1;   // 자기 앞의 50us보다 길면 '1'이다
```

절대 시간이 아니라 **같은 루프로 센 두 값을 비교**한다. 클럭이나 컴파일러 최적화가 달라져
루프 한 바퀴의 시간이 변해도 판정이 그대로 유지된다.

### 1ms 틱이 잃는 것

인터럽트를 막는 동안 MsTimer2의 Timer2 오버플로가 묻혀 **pif의 1ms 틱이 측정마다 최대 5개
사라진다.** 2초 주기에서는 0.25%, 하루로 치면 3.6분이다. **Mega라고 나아지지 않는다** — 같은
16MHz AVR 코어다.

이 예제에서 그 틱을 보는 것은 로그 타임스탬프뿐이라 2초 주기를 그대로 두었다. 틱으로 시간을
세는 응용이라면 주기를 늘리거나(soilog는 5분 주기로 16.7ppm), RTC로 주기적으로 끌어당기거나,
아래 5장의 인터럽트 캡처 방식으로 바꾼다.

## 3. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일을 `PARENT-3-PROJECT_LOC/pif/...`로
링크하므로 **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`~/github/pif-example`와
`~/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Mega 2560 (atmega2560)**. `.sproject`의 `UPLOAD.PORT`는 자기 포트로 바꾼다.
3. 라이브러리 **MsTimer2 1.1.0**이 필요하다. `.project`가
   `ECLIPSE_HOME/arduinoPlugin/libraries/MsTimer2/1.1.0`을 링크한다. 같은 폴더의 `ex_hc_sr04`,
   `ex_max31855`와 같은 라이브러리다.
4. include 경로는 `.cproject`에 있다: 프로젝트 폴더, `core/core`, `core/variant`,
   `libraries/MsTimer2`, `../../../pif/include`.

직접 빌드한다면 필요한 pif 소스는 이것이다. 타이머 매니저(`pif_timer*.c`)는 없다 — 이 예제는
주기 태스크만 쓴다.

```
pif/source/core/          pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c
pif/source/communication/ pif_uart.c pif_transport.c
```

## 4. 결과 보기

115200bps로 열면 이렇게 나온다. L LED(D13)는 500ms마다 토글하는 하트비트다.

```
****************************************
***             ex_dht11             ***
***       Dec 13 2026 11:20:04       ***
****************************************

00.000 T 00/01/01 00:00
00.000 I Period=2000ms Task=3/3

02.015 I Temp=23.0C Humi=45%  raw=2D 00 17 00 44
04.030 I Temp=23.0C Humi=45%  raw=2D 00 17 00 44
06.045 I Temp=23.1C Humi=46%  raw=2E 00 17 01 46
```

`raw`는 프레임 다섯 바이트 그대로다. RH 정수, RH 소수, T 정수, T 소수, 체크섬. **DHT11은 소수
바이트가 0인 개체가 많다.** 일부는 하위 니블에 0.1 단위를 싣고 최상위 비트로 음수를 나타내는데,
`app_main.cpp`가 그 두 가지를 모두 받는다.

줄 간격이 2.000초가 아니라 2.015초쯤인 것은 **시작 펄스 20ms가 더해지고 틱 5개가 빠지기**
때문이다(2장).

실패하면 이렇게 나온다. 바로 재시도하지 않는다 — 센서가 그 간격을 받아 주지 않고, 다음 주기가
2초 뒤다.

```
08.055 W DHT11: no frame (OK=3 NG=1)
10.070 W DHT11: out of range  raw=4F 00 7B 00 CA
```

| 증상 | 보통 원인 |
|---|---|
| `no frame`이 계속 | 배선, 또는 `PIN_DHT11_DATA`와 `DHT11_LEVEL()`이 다른 핀을 가리킨다 |
| `no frame`이 간헐적 | 케이블이 길거나 접촉이 나쁘다. DHT11은 원래 10회에 한두 번 실패하는 센서다 |
| `out of range` | 개체 불량이거나, 겨울 실외라 영하다. DHT11은 0도 미만을 읽지 못한다 |
| 아무것도 안 나오고 LED도 안 깜박인다 | `portSetup()`이나 `appSetup()`이 FALSE를 돌려준 것이다. 그러면 `pif_Init()`이 태스크를 모두 지우고, 로그는 UART 송신 태스크로만 나가므로 쌓인 줄이 끝내 나오지 않는다. **화면이 비어 있는 것 자체가 설정 실패의 신호다** |

## 5. 더 해 볼 것

- **인터럽트 캡처로 바꿔 보기.** D2나 D3(외부 인터럽트)에 데이터선을 옮기고 에지마다
  `micros()`를 찍으면 인터럽트를 막지 않아도 된다. 1ms 틱을 잃지 않는 대신 에지 하나에 ISR
  진입 비용이 붙는다. `ex_hc_sr04`가 에코 핀을 그렇게 다룬다.
- **DHT22(AM2302)로 바꿔 보기.** 프레임 길이는 같은 40비트지만 습도와 기온이 각각 16비트
  0.1 단위이고, 음수는 최상위 비트로 나타낸다. `app_main.cpp`의 환산만 바꾸면 되고
  `port_main.cpp`는 그대로다.
- **실패율을 재 보기.** `s_ok_count`와 `s_ng_count`가 로그에 나온다. 너무 잦으면
  `DHT11_WAIT_LIMIT`과 배선을 본다.
- **`PIF_USE_TASK_STATISTICS`를 켜 보기.** 40비트 구간이 태스크의 블록 시간으로 얼마인지
  (약 5ms) 그대로 보인다. 다른 태스크가 그만큼 밀린다는 뜻이다.

## 6. 검증한 범위

**실제 KY-015와 실제 Mega로는 시험하지 않았다.** 이 환경에 AVR 툴체인이 없다.

- `app_main.cpp`, `port_main.cpp`, `ex_dht11.cpp`를 `Arduino.h`/`MsTimer2.h` 스텁과 함께
  `arm-none-eabi-g++ 14.3`으로 `-Wall -Wextra` 경고 없이 컴파일했고, 위 3장의 pif 소스 8개와
  부분 링크해 **미해결 심볼이 없음**을 확인했다(libc와 컴파일러 런타임 제외). `.project`의 pif
  파일 목록이 이 예제에 충분하다는 뜻이다.
- **비트 복호 논리는 합성 파형으로 확인했다.** `portDht11Read()`의 대기 루프와 비트 조립을
  파이썬으로 그대로 옮기고, 1us에 루프 한 바퀴로 샘플링한 DHT11 파형을 먹였다. MSB 우선 조립,
  응답 펄스(80us LOW + 80us HIGH) 건너뛰기, 체크섬, 그리고 `0x00`/`0xFF`/`0xAA`/`0x55` 패턴이
  모두 복원된다. 체크섬이 틀린 프레임, 레벨이 바뀌지 않는 핀(센서 없음), 중간에 끊긴 프레임은
  모두 실패로 떨어진다. `app_main.cpp`의 소수·부호 환산도 23.0도, 24.5도, −5.5도로 확인했다.
- 타이밍과 레지스터는 검증 대상이 아니다. 루프 한 바퀴의 실제 시간, D9=PH6, MsTimer2와 겹치는
  5ms는 **보드에서 확인해야 한다.**
- 같은 비트뱅잉 접근을 `pif-pro-example`의 `soilog`가 쓰고 있다. 그쪽도 하드웨어 실측은
  아직 미결이다.
