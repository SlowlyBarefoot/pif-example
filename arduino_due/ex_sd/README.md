# ex_sd

SD/microSD 카드를 **SPI**로 붙여 보는 예제다. 카드를 깨우고, 무엇인지 알아내고, 섹터를 읽고 쓴다.

핵심은 `app_main.cpp`가 **버스를 모른다**는 것이다. `pif_sd`가 카드를 `PifSd` 하나로 보여 주고, 버스 모듈이 그것을 채운다. Due에서 그 모듈은 `pif_sd_spi`이지만, 응용 코드를 한 글자도 건드리지 않고 `pif_sd_sdio`로 바꿔 끼울 수 있다. 같은 응용을 SDIO로 돌리는 예제가 **[nucleo_f411re/ex_sd](../../nucleo_f411re/ex_sd)**에 있다.

```
app_main.cpp          pifSd_Start() / pifSd_Read() / pifSd_Write()
      |
   PifSd             (pif/include/storage/pif_sd.h)
      |
pif_sd_spi           (버스 모듈. SDIO 쪽은 pif_sd_sdio)
      |
port_main.cpp: SPI 라이브러리
      |
SPI0 (ICSP 헤더)
```

## 1. Due에서 SDIO를 쓰지 않는 이유

SAM3X8E에는 HSMCI(SD 모드 컨트롤러)가 있지만, **기성 Arduino Due에서는 쓸 수 없다.** 여섯 신호 중 하나가 헤더에 나오지 않는다.

| HSMCI | SAM3X8E | Due 핀 | 헤더에 나오나 |
|---|---|---|---|
| MCCK (CLK) | PA19 | D42 | 예 |
| MCCDA (CMD) | PA20 | D43 | 예 |
| **MCDA0 (DAT0)** | **PA21** | **73번 = 보드의 TX LED** | **아니다** |
| MCDA1 (DAT1) | PA22 | A3 | 예 |
| MCDA2 (DAT2) | PA23 | A2 | 예 |
| MCDA3 (DAT3) | PA24 | A1 | 예 |

DAT0은 1비트든 4비트든 반드시 필요한 선인데, PA21은 주황색 TX LED에만 연결되어 있고 어느 헤더에도 나오지 않는다. 공식 variant 파일(`variants/arduino_due_x/variant.cpp`의 `// LED AMBER TXL`, `variant.h`의 `PIN_LED_TXL (73u)`)로 확인한 사실이다. LED 패드에 선을 납땜하면 되기는 하지만, LED가 신호선에 매달려 부하가 걸리고 실기로 검증할 수도 없어 이 예제에서는 SDIO를 넣지 않았다.

SDIO가 필요하면 Nucleo-F411RE 예제를 본다. 그 보드는 여섯 선이 모두 morpho 헤더에 나와 있어 그냥 된다.

## 2. 연결

**Due의 SPI는 D11/D12/D13에 없다.** Uno와 다르다. 6핀 ICSP 헤더(또는 그 별칭인 74/75/76번 핀)에만 나온다.

| 카드 | Due 핀 | SAM3X8E |
|---|---|---|
| MISO (DO) | ICSP 1번 (= 74) | PA25 |
| MOSI (DI) | ICSP 4번 (= 75) | PA26 |
| SCK (CLK) | ICSP 3번 (= 76) | PA27 |
| CS | **D9** | PC21 |
| VCC | 3.3V | |
| GND | GND | |

- CS는 `port_main.cpp`의 `SD_SPI_CS_PIN`이다. D9를 고른 이유는 SPI 역할이 없는 평범한 디지털 핀이라서다. D4, D10, D52, 78번은 SPI 라이브러리가 하드웨어 칩셀렉트로 쓰는 핀이므로 피했다.
- 클럭은 `act_set_clock`이 바꾼다. 시작은 400kHz(분주 210), 카드를 찾은 뒤 21MHz(분주 4)다. Due의 SPI 클럭은 `MCK / 분주`이고 MCK가 84MHz라서 25MHz 아래의 가장 빠른 단계가 21MHz다.

**Due의 모든 핀은 3.3V다.** 5V 레귤레이터와 레벨 시프터가 달린 "Arduino SD 쉴드"류 모듈을 3.3V로 쓰면 시프터가 동작하지 않는 것이 흔하다. 3.3V 직결용 microSD 브레이크아웃을 쓰는 쪽이 확실하다.

## 3. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 15개, 소스 15개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`d:/github/pif-example`와 `d:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, 코어, variant, `libraries/SPI/src`, `../../../pif/include`.
4. 라이브러리 `SPI`는 링크되어 있다.

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/        pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                        pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c pif_dlist.c
pif/source/communication/ pif_uart.c pif_transport.c
pif/source/display/     pif_led.c
pif/source/monitor/     pif_collect_signal.c
pif/source/storage/     pif_sd.c pif_sd_spi.c
```

## 4. 결과 보기

Programming 포트를 115200bps로 연다. L LED가 0.5초마다 깜박인다.

카드가 없으면 2초마다 이렇게 나온다.

```
W No card: step=1 error=14
```

`step`은 `PifSdStep`, `error`는 `PifError`다. `1`은 `PIF_SDS_CMD0`로 CMD0에 아무 답이 없었다는 뜻이고, `14`는 `E_CANNOT_FOUND`다. 카드를 넣으면 다음 주기에 잡힌다.

```
I SD bus: SPI (pif_sd_spi)
I Card: SDHC/SDXC on SPI
I   62333952 sectors, 30436 MB, OCR C0FF8000
I   sector 1 is at 1
I Sector 0: EB 00 00 00 ... 55 AA (boot signature)
I Write test: 8 sectors written, read back and restored
I   a sector took 1820us on average, 4350us at worst
```

- `sector 1 is at` — 섹터를 가리키는 커맨드 인자다. SDHC는 섹터 번호(`1`), 표준 용량 카드는 바이트 주소(`512`)다. `pifSd_Address()`가 그 차이를 흡수하므로 위 계층은 몰라도 된다.
- 쓰기 시험은 카드 **끝쪽** 8섹터에 쓴 뒤 원래 내용을 되돌려 놓는다. 파일 시스템은 앞쪽에 테이블을 두므로 끝을 쓴다.
- 카드가 일할 동안 CPU가 잡혀 있으므로 그 사이 LED가 멈춘다. `pifSd_` 함수들이 "마감이 있는 루프에서 부르지 말라"고 하는 이유가 이것이다.

## 5. 파일 시스템은?

이 예제는 블록 계층까지다 — 512바이트 섹터를 읽고 쓴다. pif는 파일 시스템을 품지 않는다.

그 위에 FAT을 올린 예제가 바로 옆에 있다: **[ex_sd_fatfs](../ex_sd_fatfs)**. 배선과 `port_main.cpp`의 SD 연결부는 이 예제와 똑같고, pif의 `pif_fatfs.c` 한 파일이 FatFs의 `disk_read`/`disk_write`를 `pifSd_Read`/`pifSd_Write`로 잇는다. `mount`/`ls`/`cat`/`write`/`mkfs` 같은 명령을 터미널에서 쓸 수 있다.

실제 펌웨어에서 쓰는 예는 `pif-flight`의 `source/flight/sdcard.c`다.

## 6. 검증한 범위

Sloeber의 arm-none-eabi-gcc 4.8.3으로 `-Wall -Wextra` 경고 없이 컴파일되고, 코어·variant·libsam과 함께 완전한 펌웨어로 링크된다(플래시 28,804바이트, RAM 약 4.1KB, 미해결 심볼 없음).

**실제 카드로는 시험하지 않았다.** 핀 매핑은 공식 Arduino SAM variant 파일에서 확인했다.
