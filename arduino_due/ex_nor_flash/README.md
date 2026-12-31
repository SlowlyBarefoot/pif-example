# ex_nor_flash

W25Q64 같은 **SPI 시리얼 NOR 플래시**를 붙여 보는 예제다. JEDEC ID로 무엇인지 알아내고, 섹터를 지우고, 페이지 경계를 넘겨 프로그램하고, 읽어서 맞춰 보고, 32KB·64KB 블록 소거가 자기 범위만 지우는지 확인한다.

`app_main.cpp`는 **칩을 모른다.** `pif_nor_flash`가 JEDEC 명령 집합을 쓰는 모든 부품을 `PifNorFlash` 하나로 보여 준다. Winbond W25Q, Macronix MX25L, GigaDevice GD25Q, ISSI IS25LP가 다 같은 명령에 답하므로, 어느 칩인지는 로그에 찍히는 ID로만 드러난다.

```
app_main.cpp          pifNorFlash_Erase() / _Program() / _Read() / _StartEraseSector()
      |
  PifNorFlash         (pif/include/storage/pif_nor_flash.h)
      |
  PifSpiDevice        (pif_spi: 주소 단계와 더미 단계를 붙여 주는 레지스터 모델)
      |
port_main.cpp: SPI 라이브러리
      |
SPI0 (ICSP 헤더)
```

## 1. 연결

**Due의 SPI는 D11/D12/D13에 없다.** Uno와 다르다. 6핀 ICSP 헤더(또는 그 별칭인 74/75/76번 핀)에만 나온다.

| W25Q64 | Due 핀 | SAM3X8E |
|---|---|---|
| DO (MISO) | ICSP 1번 (= 74) | PA25 |
| DI (MOSI) | ICSP 4번 (= 75) | PA26 |
| CLK (SCK) | ICSP 3번 (= 76) | PA27 |
| CS | **D9** | PC21 |
| VCC | 3.3V | |
| GND | GND | |
| **WP, HOLD** | **3.3V** | |

- CS는 `port_main.cpp`의 `FLASH_CS_PIN`이다. D9를 고른 이유는 SPI 역할이 없는 평범한 디지털 핀이라서다. D4, D10, D52, 78번은 SPI 라이브러리가 하드웨어 칩셀렉트로 쓰는 핀이므로 피했다.
- **WP와 HOLD는 반드시 3.3V로 올려 둔다.** 둘 다 active low다. 띄워 두면 대개 high로 읽혀 동작하다가 어느 날 안 된다. 프로그램이나 소거가 **에러 없이** 아무 일도 안 일으키는 것이 WP가 떠 있을 때의 모습이다. 브레이크아웃은 보통 이미 올려 놓았다.

**3.3V인 이유.** 이 칩은 2.7~3.6V 부품이고 핀이 5V 내성이 없다. Due는 모든 핀을 3.3V로 구동하므로 레벨 시프터가 어디에도 필요 없다 — 이 조합은 그냥 맞는다. 다만 Uno용으로 파는 브레이크아웃에는 레귤레이터와 시프터가 달려 VCC에 5V를 기대하는 것이 있으니, 배선 전에 보드를 확인한다.

## 2. 클럭

`pif_conf.h`의 `PIF_NOR_FLASH_SPI_HZ`가 전부다. `pif_nor_flash`가 이 값을 `pifSpiPort_AddDevice()`에 넘기므로, 런타임에 바꾸는 함수는 없다.

Due의 SPI 클럭은 `MCK / 분주`이고 MCK가 84MHz, 분주는 1~255다. `_actFlashSetup()`은 분주를 **올림**으로 계산한다 — 칩이 감당한다고 한 것보다 빠르게 몰지 않기 위해서다.

| 배선 | 권장 | 분주 | 실제 |
|---|---|---|---|
| 긴 듀폰선, 브레드보드 | 4MHz | 21 | 4.0MHz |
| 보통 (이 예제의 기본값) | 8MHz | 11 | 7.636MHz |
| 짧고 단정한 배선 | 21MHz | 4 | 21.0MHz |

`pif_nor_flash`의 기본값은 50MHz인데, 그것은 **부품이 감당하는 값**이지 배선이 감당하는 값이 아니다. 로그에 "asked for"와 "driven at"이 같이 찍히므로 분주가 실제로 얼마가 되었는지 보고 올리면 된다.

## 3. pif_conf.h의 두 스위치

```c
//#define PIF_USE_NOR_FLASH_FAST_READ
//#define PIF_USE_NOR_FLASH_EXTENDED_ADDRESS
```

- **fast read (0x0B)** — 평범한 읽기 명령(0x03) 대신 fast read를 쓴다. 프레임마다 더미 바이트가 하나 더 붙고, 그 대신 50MHz 위에서도 된다. **Due에서는 속도상 아무 이득이 없다** — 실측으로 4096바이트 읽기가 9834us에서 9838us가 됐다(+0.04%). 7절에 그 대조가 있다. 그래도 넣어 둔 것은, 이 스위치가 바꾸는 것이 속도가 아니라 **프레임의 모양**이기 때문이다. 명령 하나에 더미 바이트가 끼어들어도 주소가 제자리에 가는지는 실물에서 한 번 봐 두는 편이 좋다. `PIF_NOR_FLASH_SPI_HZ`가 50MHz를 넘으면 `pif_nor_flash`가 알아서 정의한다. 그 클럭에서 0x03은 실패하는 게 아니라 **틀린 바이트를 돌려주기** 때문이다.
- **extended address** — 첫 16MB 너머를 확장 주소 레지스터로 닿는다. W25Q64는 8MB라 필요 없다. W25Q256(32MB)이라면 쓴다.

## 4. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 16개, 소스 16개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`d:/github/pif-example`와 `d:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, 코어, variant, `libraries/SPI/src`, `../../../pif/include`.
4. 라이브러리 `SPI`는 링크되어 있다.

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c pif_dlist.c
pif/source/communication/ pif_uart.c pif_transport.c pif_device_reg.c pif_spi.c
pif/source/display/       pif_led.c
pif/source/monitor/       pif_collect_signal.c
pif/source/storage/       pif_nor_flash.c
```

`ex_sd`와 달리 `pif_device_reg.c`와 `pif_spi.c`가 들어간다. 플래시의 한 명령은 "명령 바이트 + 주소 3바이트 (+ 더미) + 데이터"라는 한 틀이고, 그 틀을 만드는 것이 `pif_spi`의 레지스터 모델이기 때문이다.

## 5. 결과 보기

Programming 포트를 115200bps로 연다. L LED가 0.5초마다 깜박인다.

칩이 없으면 3초마다 이렇게 나온다.

```
W Nothing answered on the bus: error=14 (no JEDEC ID: check CS, MISO and 3.3V)
```

`14`는 `E_CANNOT_FOUND`다. MISO가 떠 있으면 ID가 `FF FF FF`로, CS가 안 내려가면 `00 00 00`으로 읽히는데 둘 다 여기로 떨어진다. 칩을 붙이면 다음 주기에 잡힌다.

```
I Flash: JEDEC EF 40 17
I   8192 KB (64 Mbit), 2048 sectors of 4096, 128 blocks of 65536
I   maker EF (Winbond), asked for 8000000 Hz, driven at 7636363 Hz
I   reads with the plain read command (0x03), good to 50MHz
W The tests erase the last 64KB of the chip, from 007F0000
I Sector erase (4KB): 40201us
I Program 600 bytes from offset 200: 2627us, 4 pages
I   read back and verified
I Read 4096 bytes in 9834us, 406 KB/s
I 32KB erase cleared its eight sectors and left the eight above them
I 64KB erase cleared all sixteen
I Erase times: 4KB 38232us, 32KB 121963us, 64KB 170143us
I   per KB: 4KB 9558us, 32KB 3811us, 64KB 2658us
I   the whole 8192 KB chip: 78 s in sectors, 21 s in 64KB blocks
I Erase left alone: over in 39319us, 1722 polls of the status register
I   the sector came out erased, and reads were refused while it ran
I All tests passed
```

JEDEC ID는 `EF 40 17`이 W25Q64다. 용량은 셋째 바이트에서 나온다 — `0x17`은 `1 << 0x17` = 8MB.

- **마지막 64KB를 지운다.** 칩에 뭔가 들어 있다면 앞쪽일 가능성이 높아서다 — 파일 시스템도 `pif_littlefs`도 테이블을 앞에 둔다. 그래도 칩에 지우면 안 되는 것이 있다면 이 예제를 올리지 않는다.
- **프로그램이 600바이트에 4페이지인 이유.** NOR 플래시의 프로그램은 256바이트 페이지를 넘어가지 못하고, 넘어가면 그 페이지 **처음으로 되감긴다**. 오프셋 200에서 600바이트는 56 + 256 + 256 + 32로 잘리고, 그 네 조각을 `pifNorFlash_Program()`이 알아서 나눠 각각 끝날 때까지 기다린다. 응용이 페이지를 몰라도 되는 지점이 여기다.
- **소거 뒤 0xFF를 확인하는 이유.** 프로그램은 비트를 끄기만 한다. 섹터가 전부 1로 올라오지 않았다면 써 넣은 패턴은 둘의 AND가 되고, 소거가 안 된 것이 "데이터가 틀렸다"로 보인다. 그래서 패턴을 쓰기 전에 1인지부터 본다.
- **블록 소거의 핵심은 맨 끝의 산술이다.** 블록 하나는 섹터 하나의 몇 배가 걸리지만 섹터 여덟·열여섯 개를 대신한다. 칩 전체를 섹터로 밀면 92초, 64KB 블록으로 밀면 19초 — 지상에서 기다릴 수 있는 시간과 없는 시간의 차이다.
- **`Erase left alone`**이 `pifNorFlash_StartEraseSector()` + `pifNorFlash_CheckBusy()` 짝이다. 소거가 도는 동안 칩에 대한 다른 접근은 전부 `E_INVALID_STATE`로 거절된다 — 1이 되어 가는 중인 섹터를 읽지 못하게. 예제의 폴링 루프는 제자리에서 돌지만, 실제 응용은 폴 사이에 태스크에서 **빠져나간다**. 그것이 이 짝의 용도다.
- **그동안 LED가 멈춘다.** `pifNorFlash_Erase()`와 `_Program()`은 칩이 끝날 때까지 CPU를 붙잡고, pif 태스크는 끝나야 다음 차례가 온다. 마감이 있는 루프에서 부르면 안 되는 이유이고, `_leftAloneTest()`가 그 유일한 출구다.

위는 **실제 W25Q64에서 받은 로그**다 (8MHz, 듀폰선). 숫자를 데이터시트와 맞춰 보면 이렇다.

| 소거 단위 | 실측 | 데이터시트 전형 | 최대 |
|---|---|---|---|
| 4KB 섹터 | 38.2ms | 45ms | 400ms |
| 32KB 블록 | 122.0ms | 120ms | 1600ms |
| 64KB 블록 | 170.1ms | 150ms | 2000ms |

- 4KB 소거는 로그에 **세 번** 나오는데 — 첫 시험 40201us, 블록 시험 38232us, 방치 시험 39319us — 서로 5% 안에 들어온다. 같은 동작을 세 경로로 잰 값이 일치하므로 측정 자체가 믿을 만하다.
- **칩 전체를 블록으로 미는 데 21초**는 데이터시트의 chip erase 전형값(20초)과 사실상 같다. 블록으로 지우는 것이 chip erase 명령만큼 빠르다는 뜻이고, 그러면서 어디까지 지울지는 고를 수 있다. 섹터로 밀면 78초다 — 3.6배.
- 방치 시험의 폴 하나는 39319/1722 = **22.8us**다. 상태 레지스터 읽기는 2바이트짜리 대화인데, 칩셀렉트를 올렸다 내리는 `digitalWrite()` 두 번과 pif 호출 층이 거기 얹힌다. 제자리에서 돌리는 폴링이 비싸다는 것이 여기 그대로 보인다 — 태스크에서 빠져나갔다 돌아오면 몇 번으로 끝난다.

**읽기 406 KB/s는 버스가 아니라 소프트웨어가 정한 값이다.** 7.636MHz면 선 위의 한계는 932 KB/s이므로 43.6%, 바이트당 2.40us인데 선 위의 바이트는 1.05us다. 나머지 1.35us는 `_actFlashTransfer()`의 **바이트마다 부르는 `SPI.transfer()`**다 — 함수 호출, 모드 조회, `SPI_SR_RDRF` 폴링이 바이트마다 붙는다. 그래서 이 수치는 배선의 품질이 아니라 포트 접착부의 비용을 재고 있다. 더 빠르게 읽어야 한다면 분주를 낮추기 전에 PDC(DMA)로 블록 전송을 하는 쪽이 먼저다. fast read를 켜도 9838us로 거의 그대로인 것이 같은 이야기를 한다 — 프레임마다 더미 1바이트가 늘어 봐야 바이트당 2.40us 앞에서는 보이지 않는다. 반대로 소거와 프로그램 시간은 칩이 지배하므로 이 오버헤드와 무관하고, 위 표가 그것을 보여 준다.

## 6. 그 위에는?

이 예제는 블록 계층까지다 — 지우고, 쓰고, 읽는다. 파일 시스템은 없다.

pif에는 `pif_littlefs.c`가 있어 littlefs를 이 드라이버 위에 올린다. littlefs는 NOR 플래시를 위해 만들어진 파일 시스템이라 FAT보다 이 부품에 맞다 — 마모 평준화를 스스로 하고, 전원이 중간에 나가도 견딘다.

SD 카드 쪽 이야기는 **[ex_sd](../ex_sd)**와 **[ex_sd_fatfs](../ex_sd_fatfs)**에 있다. 두 매체의 성격 차이는 분명하다: SD는 수십 GB에 섹터를 덮어쓸 수 있고, NOR 플래시는 8MB에 쓰기 전에 지워야 하지만 훨씬 작고 단단하고 SD 카드 소켓이 필요 없다.

## 7. 검증한 범위

**실제 W25Q64(Winbond, JEDEC `EF 40 17`)에서 전 항목이 통과했다** — 2026년 12월 31일, Arduino Due, 8MHz, 듀폰선 배선. **읽기 명령 두 가지 모두로 돌렸다.** 위 5절의 로그가 기본 설정(0x03)의 결과 그대로다. 확인된 것은 이렇다.

- JEDEC ID로 부품과 용량(8MB)을 알아내는 것
- 4KB 소거 뒤 전 영역이 0xFF로 올라오는 것
- 페이지 경계를 두 번 넘는 600바이트 프로그램이 네 조각으로 잘려 올바르게 들어가고 그대로 읽히는 것
- 32KB 소거가 아래 여덟 섹터만, 64KB 소거가 열여섯 전부를 지우는 것 — 각각 블록 안의 엉뚱한 주소(`+0x1234`, `+0xABCD`)에서 불러도 블록 경계로 맞춰지는 것
- `StartEraseSector()` 중의 읽기가 `E_INVALID_STATE`로 거절되고, `CheckBusy()`가 끝을 알리는 것
- **fast read(0x0B)의 더미 바이트**가 제자리에 들어가는 것 — 켠 채로 위 전부가 다시 통과했다

### 0x03과 0x0B 대조

같은 칩, 같은 배선, 같은 8MHz에서 `PIF_USE_NOR_FLASH_FAST_READ`만 바꿔 두 번 돌린 결과다.

| | 0x03 (기본) | 0x0B (fast read) | 차이 |
|---|---|---|---|
| 4096바이트 읽기 | 9834us (406 KB/s) | 9838us (406 KB/s) | **+0.04%** |
| 4KB 소거 (세 측정) | 40201 / 38232 / 39319us | 39189 / 40743 / 40987us | ±7% 안 |
| 32KB 소거 | 121963us | 121928us | −0.03% |
| 64KB 소거 | 170143us | 174976us | +2.8% |
| 상태 폴 하나 | 22.8us | 22.9us | — |
| 플래시 크기 | 34,684바이트 | 34,692바이트 | +8바이트 |

읽기 시간이 사실상 그대로인 것이 핵심이다. 이 벤치는 600바이트씩 7프레임이므로 fast read가 더 보내는 것은 **더미 7바이트**뿐이고, 바이트당 2.40us로 쳐도 17us — 9834us 안에서는 보이지 않는다. 실제로 측정된 차이는 4us였다. 소거 시간이 명령에 따라 달라질 이유는 없는데 실제로 달라지지 않았고(32KB는 두 번이 0.03% 차이다), 폴 비용도 22.8 대 22.9us로 같다. 즉 **바뀐 것은 읽기 프레임의 모양뿐이고 나머지는 그대로**라는 것이, 두 실행을 나란히 놓으면 그대로 읽힌다.

데이터가 매번 맞게 읽혔다는 것이 이 시험의 진짜 수확이다. 더미 바이트를 하나 잘못 세면 읽은 값이 한 바이트씩 밀리고, `_pattern()`이 주소마다 다른 값을 쓰므로 그런 어긋남은 바로 걸린다.

### 빌드

Sloeber의 arm-none-eabi-gcc 4.8.3으로 `-Wall -Wextra` 경고 없이 되고, 코어·variant·libsam과 함께 완전한 펌웨어로 링크된다(미해결 심볼 없음). 정적 RAM은 약 3.8KB에 로그 힙 2KB다.

**아직 실기로 보지 않은 것은 `PIF_USE_NOR_FLASH_EXTENDED_ADDRESS` 하나뿐이다.** 빌드와 링크만 확인했다(34,884바이트). W25Q64는 8MB라 확장 주소 레지스터가 쓰이지 않으므로 **이 칩으로는 애초에 시험할 수 없다** — W25Q256 같은 16MB 초과 부품이 있어야 한다. 그쪽은 pif의 `test_pif_nor_flash_ext`가 칩 에뮬레이터로 검증한다.
