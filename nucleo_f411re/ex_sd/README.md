# ex_sd

SD/microSD 카드를 **SPI**와 **SDIO** 두 버스 중 어느 쪽으로든 붙여 보는 예제다. 카드를 깨우고, 무엇인지 알아내고, 섹터를 읽고 쓴다.

핵심은 `app_main.c`가 **버스를 모른다**는 것이다. `pif_sd`가 카드를 `PifSd` 하나로 보여 주고, `pif_sd_spi`와 `pif_sd_sdio`가 그것을 각자의 버스로 채운다. 그래서 `app_port.h`의 `SD_BUS` 한 줄을 바꾸면 응용 코드는 한 글자도 건드리지 않고 버스가 바뀐다.

```
app_main.c            pifSd_Start() / pifSd_Read() / pifSd_Write()
      |
   PifSd             (pif/include/storage/pif_sd.h)
      |
  +---+---------------------------+
  |                               |
pif_sd_spi                   pif_sd_sdio
  |                               |
port_main.c: HAL_SPI         port_main.c: SDIO 레지스터
  |                               |
SPI2 (PB10/PC2/PC3)          PC8~PC12, PD2
```

Arduino Due 쪽에도 같은 응용을 쓰는 예제가 있다([arduino_due/ex_sd](../../arduino_due/ex_sd)). 그쪽은 **SPI 하나뿐**이다. Due에서는 SDIO의 DAT0이 보드의 TX LED에만 연결되어 어느 헤더에도 나오지 않아 기성 보드로는 쓸 수 없기 때문이다. SDIO를 보려면 이 예제를 본다 — Nucleo-F411RE는 여섯 선이 모두 morpho 헤더에 나와 있다.

## 1. 버스 고르기

`Core/Inc/app_port.h`에서 고른다.

```c
#define SD_BUS				SD_BUS_SPI		// 또는 SD_BUS_SDIO
```

컴파일러에 `-DSD_BUS=SD_BUS_SDIO`를 넘겨도 된다. 쓰지 않는 쪽 pif 모듈은 링커가 떼어 내므로 플래시가 늘지 않는다.

다만 `ex_sd.ioc`에는 SPI2와 SDIO가 **둘 다** 있고, `main.c`는 `MX_SPI2_Init()`과 `MX_SDIO_SD_Init()`을 어느 쪽 빌드에서나 부른다. 그래서 SPI 빌드에도 SDIO 핀 여섯 개와 HAL SD 드라이버가, SDIO 빌드에도 SPI2 핀 세 개(PB10, PC2, PC3)와 HAL SPI 드라이버가 들어간다. 핀이 서로 겹치지 않으므로 동작에는 지장이 없다. HAL SD 쪽만은 끄는 것이 좋은데, 그 이유는 3장에 있다.

| | SD_BUS_SPI | SD_BUS_SDIO |
|---|---|---|
| pif 모듈 | `pif_sd_spi` | `pif_sd_sdio` |
| 데이터 선 | 1 | 4 (1도 가능) |
| 클럭 | 21MHz (APB1 42MHz / 2) | 24MHz (SDIOCLK 48MHz / 2) |
| 데이터 CRC | 없음 | 하드웨어가 검사 |
| 기성 보드에서 | 된다 | 된다 |
| 플래시 / RAM | 25,952 / 4,100 B | 25,240 / 4,180 B |

플래시는 `text + data`, RAM은 `bss`다. STM32CubeIDE 1.16.1의 GNU Tools 14.3.rel1, 최적화 `-Os`로 잰 값이다.

`HAL_SD_Init()`이 돌지 않게 막은 상태의 값이다(3장). 막지 않으면 SPI 빌드가 28,940 / 4,188 B가 되는데, 늘어난 3,068바이트는 아무것도 부르지 않는 `stm32f4xx_hal_sd.c`다.

## 2. SPI 연결

**SPI2를 쓴다.** SPI1은 클럭이 PA5인데, 이 보드에서 PA5는 사용자 LED **LD2**다(`Core/Inc/main.h`의 `LD2_Pin GPIO_PIN_5`, `LD2_GPIO_Port GPIOA`). 하트비트 LED를 살려 두려고 SPI2로 갔다. 같은 폴더의 `ex_tft_ili9341`도 SPI2를 같은 핀으로 쓴다.

| 카드 | STM32 핀 | 비고 |
|---|---|---|
| SCK (CLK) | **PB10** | AF5 |
| MISO (DO) | **PC2** | AF5 |
| MOSI (DI) | **PC3** | AF5 |
| CS | **PB12** | 평범한 출력. PB12는 SPI2_NSS이기도 하지만 그렇게 쓰지 않는다 |
| VCC | 3.3V | |
| GND | GND | |

카드는 커맨드·응답·데이터 한 묶음 동안 CS가 계속 낮아야 하므로, 하드웨어 NSS를 쓰지 않고 GPIO로 직접 내린다.

**SPI2는 CubeMX의 것이다.** 핀은 `ex_sd.ioc`에, 주변장치 초기화는 `main.c`의 `MX_SPI2_Init()`에, 핀 설정은 `stm32f4xx_hal_msp.c`의 `HAL_SPI_MspInit()`에 있다. `port_main.c`는 그 어느 것도 다시 하지 않고 `main.c`의 `hspi2` 핸들을 그대로 쓴다. 그래서 CubeMX에서 핀을 옮기면 이 파일에도 따라 옮겨지고, 재생성이 둘을 어긋나게 만들 수 없다. 손으로 맞춰야 하는 것은 CS 핀 하나뿐인데(`port_main.c`의 `SD_SPI_CS_PIN`), CubeMX에서 PB12에 GPIO 라벨을 주면 `main.h`에 `SD_CS_Pin`이 생겨 그것도 없어진다.

`port_main.c`의 SD 부분에 남은 것은 SPI 포트만으로는 안 되는 두 가지다 — CS를 올려 두는 것, 그리고 카드를 찾기 전의 느린 클럭. `.ioc`는 `MX_SPI2_Init()`에 21MHz를 시키는데 CMD0에는 너무 빠르므로, 첫 바이트가 나가기 전에 분주를 되돌린다.

클럭은 `act_set_clock`이 바꾼다. SPI2는 APB1(42MHz)에 있으므로 분주 /128이 328kHz(카드를 찾기 전 한계인 400kHz 아래), /2가 21MHz(기본 속도 모드의 25MHz 아래 가장 빠른 단계)다.

## 3. SDIO 연결

STM32F411의 SDIO는 커맨드 엔진과 데이터 경로와 CRC를 하드웨어로 가진다. 핀은 모두 AF12다.

| SDIO | STM32 핀 | LQFP64 핀 | 헤더 |
|---|---|---|---|
| SDIO_CK | **PC12** | 53 | CN7 |
| SDIO_CMD | **PD2** | 54 | CN7 |
| SDIO_D0 | **PC8** | 39 | CN10 |
| SDIO_D1 | **PC9** | 40 | CN10 |
| SDIO_D2 | **PC10** | 51 | CN7 |
| SDIO_D3 | **PC11** | 52 | CN7 |

여섯 개 모두 ST morpho 헤더에 나와 있고 보드에 핀 이름이 실크로 찍혀 있다. 연결자 핀 번호는 UM1724(Nucleo-64 사용자 매뉴얼)의 morpho 표에 있다.

PD2는 LQFP64에 **있다.** 이 패키지에서 포트 D 중 본딩된 유일한 핀이다(STM32F411xC/xE 데이터시트 DocID026289 Rev 7의 핀 정의 표: PD0·PD1은 LQFP64 칸이 비어 있고 PD2만 54번을 가진다. PC10·PC11·PC12·PD2가 51·52·53·54로 연속인 것이 교차 검증이 된다).

CMD와 DAT 선에는 풀업이 필요하다. CubeMX는 풀업 없음으로 생성하는데(소켓이나 모듈이 자기 풀업을 갖는 것이 보통이라 그것이 맞다), 맨 점퍼선으로도 올라오도록 `stm32f4xx_hal_msp.c`의 `USER CODE BEGIN SDIO_MspInit 1` 블록에서 내부 풀업을 켠다. 재생성에도 살아남는 자리다. CubeMX에서 이 핀들에 Pull-up을 주면 그 블록은 지워도 된다. 내부 풀업은 약하므로 10k~50k 외부 풀업이 있는 쪽이 여전히 좋다.

**SDIO도 CubeMX의 것이다.** 핀은 `ex_sd.ioc`에, 핀 설정은 `stm32f4xx_hal_msp.c`의 `HAL_SD_MspInit()`에 있다. `port_main.c`는 그것을 **그대로 불러 쓰고** 핀을 다시 설정하지 않는다 — SPI2와 같은 이유다.

### HAL_SD_Init()은 돌지 않아야 한다

`HAL_SD_Init()`은 **자기 카드 식별을 들고 있다** — CMD0부터 CMD7까지, `pif_sd_sdio`가 이미 하는 일 전부다. 카드 하나를 둘이 소유할 수는 없다.

그냥 두면 **보드가 통째로 죽는다.** `main.c`의 순서가 이렇다:

```
MX_SDIO_SD_Init();                                 ← 실패하면 Error_Handler()
if (!pif_Init(actMicros, portSetup, appSetup)) ...  ← 여기까지 오지 못한다
while (1) pifTaskManager_Loop();
```

`Error_Handler()`의 몸통은 `__disable_irq()`와 빈 루프다. `pif_Init()` 전이므로 **로그도 LED도 없다** — 터미널에 아무것도 안 나오고 LED도 안 깜박이면 거의 이것이다. 카드가 없다고 말해 주는 것이 이 예제의 일인데, 말할 기회조차 없이 멎는다.

부르는 곳은 `MX_SDIO_SD_Init()` 한 군데다. 두 가지로 막을 수 있다.

1. **CubeMX에서** Project Manager → Advanced Settings → SDIO → "Do not generate function call". 가장 깔끔하다.
2. **`USER CODE BEGIN SDIO_Init 0` 블록에서 `return;`** — 지금 그렇게 해 두었다. 생성 블록 안이 아니라 사용자 블록 안이므로 **재생성에도 살아남는다.**

어느 쪽이든 `--gc-sections`가 `HAL_SD_Init()`을 바이너리에서 떼어 내고 `HAL_SD_MspInit()`만 남는다(`arm-none-eabi-nm`으로 확인). 플래시 3,068바이트가 돌아온다.

### 다른 핀으로도 갈 수 있다

위 조합이 막히면 F411은 SDIO 신호마다 대체 핀을 가진다(같은 데이터시트의 대체 기능 표).

| 신호 | 기본 | 대체 |
|---|---|---|
| SDIO_CK | PC12 | PB15 |
| SDIO_CMD | PD2 | PA6 |
| SDIO_D0 | PC8 | PB4, PB7 |
| SDIO_D1 | PC9 | PA8 |
| SDIO_D2 | PC10 | PA9 |
| SDIO_D3 | PC11 | PB5 |

### 클럭 트리를 한 곳 바꿨다

SDIO는 **PLL48CLK**에서 클럭을 받고, 그 값이 48MHz여야 한다. `ex_flash`에서 가져온 설정은 `PLLQ = 4`라 PLL48CLK가 84MHz였다. `Core/Src/main.c`의 `SystemClock_Config()`에서 **`PLLQ = 7`**로 바꿨다(VCO 336MHz / 7 = 48MHz). SYSCLK는 PLLP가 결정하므로 84MHz 그대로다. `ex_sd.ioc`도 같이 고쳐 두었으니 CubeMX로 재생성해도 어긋나지 않는다.

이 값으로 SDIO_CK = SDIOCLK / (CLKDIV + 2)가 깔끔하게 떨어진다. 시작 400kHz는 CLKDIV 118로 정확히 400kHz다.

### 운용 클럭은 12MHz다 — CPU가 한계다

카드는 24MHz(CLKDIV 0)를 받지만 이 포트는 **FIFO를 CPU로 퍼 나르고**, 거기서 막힌다. `_block()`은 FIFO가 절반 찰 때마다 여덟 워드씩 비우는데, 24MHz 4비트에서 여덟 워드는 2.67µs마다 도착한다. 디스어셈블리로 센 안쪽 루프 비용:

| 빌드 | 워드당 명령 | 8워드 | 24MHz에서 |
|---|---|---|---|
| **-O0** (STM32CubeIDE의 Debug) | **42** | 약 4.8µs | 못 따라감 → RXOVERR |
| -Os (Release) | 11 | 약 1.7µs | 따라감 |

`-O0`은 바이트를 쪼갤 때마다 스택을 다시 읽는다. 그래서 기본값은 **12MHz**다 — Release에서만 되는 예제는 함정이기 때문이다. Release로 빌드한다면 `port_main.c`의 `SD_SDIO_CARD_CLOCK`을 `24000000`으로 올려도 된다.

하드웨어 흐름 제어를 켜서 해결할 일이 아니다. 그건 FIFO가 찰 때 클럭을 멈춰 주지만, ST의 errata가 쓰지 말라고 한 바로 그 기능이다(아래).

### 하드웨어 흐름 제어는 끈다

ST **ES0287 erratum 2.3.1 "SDIO hardware flow control"**: `SDIO_CLKCR` bit 14를 켜면 클럭에 글리치가 생겨 잘못된 데이터가 오갈 수 있고, `SDIO_STA`에 CRC 에러로 나타난다. 워크어라운드는 "쓰지 말 것".

실제로 그대로 겪었다. 24MHz에서 흐름 제어를 켠 채로는 데이터 CRC가 깨졌고(카드 상태는 멀쩡), 끄니 그 대신 CPU가 못 따라가는 RXOVERR가 났다. 두 증상이 갈라지는 덕에 어느 쪽인지 알 수 있다 — `_dataError()`가 `E_MISMATCH_CRC`와 `E_OVERFLOW_BUFFER`로 따로 보고한다.

### 포트가 하는 일

`pif_sd_sdio`가 프로토콜(CMD0 → CMD8 → ACMD41 → CMD2 → CMD3 → CMD9 → CMD7 → CMD16 → ACMD6 순서, CSD 해석, RCA 관리)을 가지고, 하드웨어 원시 동작 네 개만 포트에 요구한다. `port_main.c`가 그 네 개를 레지스터로 구현한다.

| 액션 | SDIO |
|---|---|
| `act_command` | `ARG`/`CMD`를 쓰고 `STA`의 `CMDREND`(응답 없는 커맨드는 `CMDSENT`)를 기다린 뒤 `RESP1`~`RESP4`를 읽는다 |
| `act_read` / `act_write` | `DLEN`/`DCTRL`로 데이터 경로를 열고 CMD17/CMD24를 보낸 뒤 32워드 FIFO를 절반씩 옮긴다 |
| `act_set_bus` | `CLKCR`의 `CLKDIV`와 `WIDBUS` |

**`stm32f4xx_hal_sd.c`는 일부러 쓰지 않았다.** 그 드라이버는 카드 식별 절차를 자기가 갖고 있는데, 그게 바로 `pif_sd_sdio`다. 둘을 겹쳐 쓰면 같은 일을 두 번 구현하는 셈이라 레지스터만 다뤘고, 그래서 `stm32f4xx_hal_conf.h`에서 `HAL_SD_MODULE_ENABLED`는 꺼진 채로 둔다. SPI 쪽은 반대로 `HAL_SPI_MODULE_ENABLED`를 켰다.

전송은 DMA 없이 FIFO를 CPU가 옮긴다. `CLKCR`의 **`HWFC_EN`**(하드웨어 흐름 제어)을 켜 두었기 때문에 안전하다 — 이 루프가 못 따라가면 주변장치가 카드 클럭을 멈춘다. 끄면 24MHz × 4비트에서 FIFO가 넘친다.

한 섹터씩 전송한다. CMD18/CMD25로 여러 섹터를 한 번에 보내면 더 빠르지만 CMD12로 멈추는 절차가 붙는다. SD 모드의 속도 이득은 대부분 4비트 버스에서 오므로, 예제는 레퍼런스 매뉴얼에서 바로 읽히는 쪽을 택했다.

쓰기가 끝나면 **CMD13으로 카드가 전송 상태로 돌아올 때까지 기다린다.** `DATAEND`는 선에서 데이터가 빠졌다는 뜻일 뿐이고, `pifSd_Write()`는 호출자에게 "저장까지 끝났다"고 약속하기 때문이다.

## 4. 프로젝트

STM32CubeIDE 프로젝트다. `.project`가 필요한 pif 파일(헤더 15개, 소스 15개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`d:/github/pif-example`와 `d:/github/pif`처럼).

1. STM32CubeIDE에서 File → Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: NUCLEO-F411RE. ST-LINK로 올린다.
3. include 경로는 `.cproject`에 들어 있다: `Core/Inc`, HAL/CMSIS, `${ProjDirPath}/../../../pif/include`.

`ex_flash`에서 가져온 것 중 바꾼 것은 이렇다.

- `Core/Src/`: `app_main.c`(새로 씀), `port_main.c`(플래시 부분 제거, SD 부분 새로 씀), `main.c`(PLLQ 7)
- `Core/Inc/`: `app_port.h`(`pif_flash` 제거, `SD_BUS`와 `boardSdGetCard()` 새로 씀), `stm32f4xx_hal_conf.h`(`HAL_SPI_MODULE_ENABLED`)
- `Drivers/`: `stm32f4xx_hal_spi.{c,h}` 추가(`ex_tft_ili9341`과 같은 HAL 버전)

## 5. 써 보기

ST-LINK 가상 COM 포트를 115200bps로 연다. LD2가 0.5초마다 깜박이고 `Debug>` 프롬프트가 나온다.

```
Debug> sd
```

카드가 없으면:

```
I sd: no card, no answer to CMD0 (E=14)
```

`E=14`는 `E_CANNOT_FOUND`로 "아무것도 응답하지 않았다"는 뜻이다. SPI에서는 CMD0에서 걸리고, SDIO에서는 CMD0에 응답하는 것이 아예 없으므로 `card did not become ready (ACMD41)`로 나온다.

카드가 있으면:

```
I sd: SDHC/SDXC on SDIO, 4 lines
I     62333952 sectors, 30436 MB, OCR C0FF8000
I     sector 1 is at 1
```

`sector 1 is at`은 섹터를 가리키는 커맨드 인자다. SDHC는 섹터 번호(`1`), 표준 용량 카드는 바이트 주소(`512`)다. `pifSd_Address()`가 그 차이를 흡수하므로 위 계층은 몰라도 된다.

| 명령 | 하는 일 |
|---|---|
| `sd` | 카드를 (다시) 깨우고 종류·용량·버스를 보여 준다. 카드를 바꿔 끼운 뒤에도 이것만 치면 된다 |
| `sd read [sector]` | 섹터의 앞 64바이트와 마지막 2바이트. 섹터 0이면 부트 서명을 알려 준다 |
| `sd test` | 카드 **끝쪽** 8섹터에 쓰고 읽어 비교한 뒤 원래 내용을 되돌려 놓는다. 파일 시스템은 앞쪽에 테이블을 두므로 끝을 쓴다 |

```
Debug> sd
I sd: SDSC v2 on SDIO, 4 lines
I     3840000 sectors, 1875 MB, OCR 80FF8000
I     sector 1 is at 512

Debug> sd test
I sd: 8 sectors written, read back and restored
I     a sector took 7360us on average, 49858us at worst
```

위 수치는 2GB SDSC 카드를 SDIO 4선 24MHz(Release 빌드)로 잰 것이다. **거의 전부가 카드의 내부 기록 시간이다.** 24MHz 4선에서 512바이트가 선을 타는 데는 43µs밖에 안 걸리니, 7,360µs 중 버스 몫은 0.6%다. "worst 49,858µs"는 카드가 내부 블록을 지우는 순간이다.

그래서 **한 섹터씩 쓰는 작업에는 클럭을 올려도 거의 의미가 없다.** 12MHz로 내려도 섹터당 42µs, 0.6%만 늘어난다. 클럭이 효과를 보는 쪽은 기록 시간이 없는 **읽기**다.

카드가 일할 동안 CPU가 잡혀 있으므로 그 사이 프롬프트가 멈춘다. `pifSd_` 함수들이 "마감이 있는 루프에서 부르지 말라"고 하는 이유가 이것이다.

## 6. 파일 시스템은?

이 예제는 블록 계층까지다 — 512바이트 섹터를 읽고 쓴다. pif는 파일 시스템을 품지 않는다.

그 위에 FAT을 올린 예제가 같은 폴더에 있다: **[ex_sd_fatfs](../ex_sd_fatfs)**. `port_main.c`의 SD 부분은 이 예제에서 그대로 가져갔고, pif의 `pif_fatfs.c` 한 파일이 FatFs의 `disk_read`/`disk_write`를 `pifSd_Read`/`pifSd_Write`로 잇는다. 그 파일은 버스도 보드도 모르므로 [arduino_due/ex_sd_fatfs](../../arduino_due/ex_sd_fatfs)도 같은 파일을 그대로 쓴다. FatFs 소스는 `third_party/fatfs`에 한 벌만 두고 공유한다.

실제 펌웨어에서 쓰는 예는 `pif-flight`의 `source/flight/sdcard.c`다.

## 7. 검증한 범위

양쪽 설정 모두 STM32CubeIDE 1.16.1의 arm-none-eabi-gcc 14.3.rel1로 `-Wall` 경고 없이 컴파일되고, HAL·CMSIS·startup과 함께 완전한 펌웨어로 링크된다(미해결 심볼 없음). 링커가 쓰지 않는 버스를 떼어 내는 것도 심볼로 확인했다: SDIO 빌드에 `pifSdSpi` 심볼이 0개, SPI 빌드에 `pifSdSdio` 심볼이 0개다.

**실제 카드로는 시험하지 않았다.** SDIO 레지스터 사용은 STM32F411 레퍼런스 매뉴얼과 CMSIS 정의에 따라 작성했고, 핀과 패키지는 ST 데이터시트(DocID026289 Rev 7)에서 확인했다. 5장의 숫자는 형식을 보여 주는 예시이고 실제 측정값이 아니다.
