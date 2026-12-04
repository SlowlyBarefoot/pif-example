# ex_rc522

RC522 보드(NXP MFRC522)를 **SPI**로 붙여 ISO/IEC 14443 Type A 카드를 읽는 예제다. 카드를 찾고, UID와 종류를 알아내고, MIFARE Classic이면 섹터 하나를 열어 블록을 덤프한다.

핵심은 `app_main.cpp`가 **버스를 모른다**는 것이다. `pif_rc522`가 리더를 `PifRc522` 하나로 보여 주고, 버스 모듈이 그것을 채운다. 흔한 RC522 보드는 칩의 EA 핀을 Low로 묶어 두기 때문에 그 모듈이 `pif_rc522_spi`지만, EA를 High로 올린 보드라면 응용 코드를 한 글자도 건드리지 않고 `pif_rc522_i2c`로 바꿔 끼울 수 있다.

```
app_main.cpp          evt_detect / pifRc522_Mifare*()
      |
   PifRc522           (pif/include/sensor/rfid/pif_rc522.h)
      |
pif_rc522_spi         (버스 모듈. I2C 쪽은 pif_rc522_i2c)
      |
port_main.cpp: SPI 라이브러리
      |
SPI0 (ICSP 헤더)
```

## 1. 연결

**Due의 SPI는 D11/D12/D13에 없다.** Uno와 다르다. 6핀 ICSP 헤더(또는 그 별칭인 74/75/76번 핀)에만 나온다.

| RC522 보드 | Due 핀 | SAM3X8E |
|---|---|---|
| SDA (= SS/CS) | **D9** | PC21 |
| SCK | ICSP 3번 (= 76) | PA27 |
| MOSI | ICSP 4번 (= 75) | PA26 |
| MISO | ICSP 1번 (= 74) | PA25 |
| IRQ | 연결하지 않는다 | |
| GND | GND | |
| RST | **D8** | PC22 |
| 3.3V | **3.3V** | |

- CS는 `port_main.cpp`의 `RC522_CS_PIN`, RST는 `RC522_RST_PIN`이다. D8/D9를 고른 이유는 SPI 역할이 없는 평범한 디지털 핀이라서다. D4, D10, D52, 78번은 SPI 라이브러리가 하드웨어 칩셀렉트로 쓰는 핀이므로 피했다.
- RST는 칩의 NRSTPD다. 이 예제는 High로 올려 두고 `act_reset`에 연결해 둔다. 선을 연결하지 않아도 동작한다 — `pifRc522_Reset()`이 소프트 리셋 명령으로 물러서기 때문이다. 다만 그 경우 칩이 완전히 멎었을 때 되살릴 방법이 없다.
- IRQ는 쓰지 않는다. 이 드라이버는 칩의 인터럽트 요청 레지스터를 폴링한다.
- **VCC는 반드시 3.3V다.** RC522는 3.3V 부품이고 Due도 전 핀이 3.3V라 중간에 아무것도 필요 없다. 5V를 물리면 모듈이 상한다(5V 보드용 레벨 시프터가 달린 변형이 아니라면).
- SPI 클럭은 `RC522_SPI_DIV`가 정한다. Due의 SPI 클럭은 `MCK / 분주`이고 MCK가 84MHz라서, 분주 12가 7MHz다. MFRC522가 받는 최대는 10MHz다.

## 2. 무엇을 하나

`appSetup()`이 리더를 세우고 `pifRc522_StartDetect()`로 300ms마다 폴링을 시작한다. 나머지는 콜백에서 일어난다.

- `evt_detect` — 카드를 골라 선택(select)한 직후에 불린다. **이 시점에 카드는 아직 선택된 상태**라서 콜백 안에서 바로 카드와 대화할 수 있다. 이 예제는 UID·SAK·종류를 찍고, MIFARE Classic이면 `_dumpSector()`로 섹터 1을 연다.
- `evt_remove` — 카드가 `detect_miss_count`회(기본 2회) 연속으로 응답하지 않으면 불린다.

폴링은 WUPA로 한다. REQA는 halt된 카드를 깨우지 못해서, 가만히 올려 둔 카드가 사라진 것처럼 보이기 때문이다. 같은 UID가 계속 잡히면 다시 보고하지 않는다.

`_dumpSector()`는 공장 출하 키 `FFFFFFFFFFFF`로 key A 인증을 한다. 누군가 키를 바꿔 둔 카드는 이 키를 받지 않고, **카드는 틀린 키에 아무 응답도 하지 않으므로** 결과가 `RC522_STATUS_TIMEOUT`으로 돌아온다. 인증은 섹터 단위로 유지되므로 블록 3개를 읽는 동안 한 번만 하면 되고, 끝나면 `pifRc522_StopCrypto1()`으로 암호를 꺼야 다음 카드와 대화할 수 있다.

## 3. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 16개, 소스 16개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`d:/github/pif-example`와 `d:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, 코어, variant, `libraries/SPI/src`, `../../../pif/include`.
4. 라이브러리 `SPI`는 링크되어 있다.

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c
pif/source/communication/ pif_device_reg.c pif_spi.c pif_uart.c pif_transport.c
pif/source/display/       pif_led.c
pif/source/monitor/       pif_collect_signal.c
pif/source/sensor/rfid/   pif_rc522.c pif_rc522_spi.c
```

## 4. 결과 보기

Programming 포트를 115200bps로 연다. L LED가 0.5초마다 깜박인다.

```
****************************************
***             ex_rc522             ***
***       Dec  4 2026 13:14:03       ***
****************************************

00.000 I RC522 on SPI, version register 92
00.000 I Looking for a card every 300ms
00.000 I Task=3/4 Timer=0/1
```

- 리더가 답하지 않으면 `pifRc522Spi_Init()`이 리셋 대기에서 50ms 만료로 실패하고, 이 줄이 대신 나온다: `E The RC522 could not be set up (error=7)`. `error=7`은 `E_TIMEOUT`이다. **그래도 L LED는 계속 깜박인다** — 리더가 없다고 `appSetup()`을 실패시키지는 않는다.
- **LED가 아예 깜박이지 않고 로그도 비어 있다면** `appSetup()`이나 `portSetup()`이 FALSE를 돌려준 것이다. 그때 `pif_Init()`은 `pif_Exit()`으로 태스크를 전부 지우는데, 로그는 UART 송신 태스크로만 나가므로 버퍼에 쌓인 줄이 끝내 나오지 않는다. 즉 **화면이 비어 있는 것 자체가 설정 실패의 신호**다.
- `version register`는 칩의 VersionReg다. `91`이 MFRC522 1.0, `92`가 2.0이다. 값싼 보드에 실린 클론은 또 다른 값을 내놓는데 대개 그대로 동작한다. `00`이나 `FF`가 나오면 배선이나 전원을 먼저 본다(그 경우 `pifRc522Spi_Init()`부터 실패해서 여기까지 오지 않는다).

MIFARE Classic 1K 카드를 올리면 이렇게 나온다.

```
00.021 I Card UID: DE AD BE EF
00.021 I   4 bytes, SAK 08, MIFARE 1KB
00.021 I   Block  4: 40 41 42 43 44 45 46 47 48 49 4A 4B 4C 4D 4E 4F
00.021 I   Block  5: 50 51 52 53 54 55 56 57 58 59 5A 5B 5C 5D 5E 5F
00.021 I   Block  6: 60 61 62 63 64 65 66 67 68 69 6A 6B 6C 6D 6E 6F
```

떼면 두 주기 뒤에 이렇게 나온다.

```
00.052 I Card gone
```

UID가 7바이트인 카드(대개 Ultralight나 NTAG)는 캐스케이드 두 단계를 거쳐 잡히고, 섹터가 없으므로 덤프는 건너뛴다.

```
I Card UID: 04 11 22 33 44 55 66
I   7 bytes, SAK 00, MIFARE Ultralight
I   No sector dump for this kind of card
```

카드가 일할 동안 CPU가 잡혀 있어서 그 사이 LED가 멈춘다. `pifRc522_` 함수들이 전부 그렇다 — 한 번의 교신은 카드가 답하거나 칩의 타이머(25ms)가 끝날 때까지 기다린다. 폴링 주기를 그보다 넉넉히 주라고 헤더에 적어 둔 이유가 이것이다.

## 5. 더 해 볼 것

`pif_rc522`는 이 예제가 쓰는 것보다 많다.

- `pifRc522_MifareWrite()` / `pifRc522_MifareUltralightWrite()` — 블록·페이지 쓰기
- `pifRc522_MifareSetValue()` / `GetValue()` / `Increment()` / `Decrement()` / `Transfer()` — 값 블록. 선불 카드 같은 용도에 쓴다
- `pifRc522_SetAntennaGain()` — 인식 거리. `RC522_RX_GAIN_48DB`가 최대다
- `pifRc522_SelfTest()` — 칩 자가 진단. FIFO의 64바이트를 그대로 돌려주므로, 데이터시트의 펌웨어별 표와 비교하는 것은 호출자 몫이다
- `pifRc522_PiccSelect()`에 `valid_bits`를 주면 여러 장 중 한 장을 UID로 지목해 고를 수 있다

**블록 0은 쓰지 않는다.** 제조사 블록이고 UID가 들어 있다. 섹터 트레일러(각 섹터의 마지막 블록)도 접근 비트를 잘못 쓰면 그 섹터가 영구히 잠긴다.

## 6. 검증한 범위

**실제 카드와 실제 Due로는 시험하지 않았다.** 이 환경에 ARM 툴체인이 없다.

대신 호스트에서 이렇게 확인했다.

- `app_main.cpp`, `port_main.cpp`, `ex_rc522.cpp`를 `Arduino.h`/`SPI.h` 스텁과 함께 `-Wall -Wextra` 경고 없이 컴파일하고, 위에 적은 pif 소스 16개와 미해결 심볼 없이 링크했다.
- 그 위에 `pif/test/sensor/rc522_emu.h`의 MFRC522 모델을 `SPI.transfer()` 뒤에 붙여 실제로 돌렸다. `port_main.cpp`가 칩셀렉트를 내리고 올리는 그대로 바이트 단위로 먹여서, 주소 바이트와 한 바이트 늦게 오는 응답까지 실제 프레이밍으로 검증된다. 위 4절의 출력은 그렇게 나온 것이다.

핀 매핑은 공식 Arduino SAM variant 파일에서 확인했다. 배선과 클럭 분주는 보드를 보고 맞출 것.
