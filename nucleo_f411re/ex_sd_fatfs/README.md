# ex_sd_fatfs — Nucleo-F411RE

SD 카드 위에 **FAT 파일 시스템**을 올리고, 시리얼 콘솔에서 파일을 다루는 예제다. `ls`, `cat`, `write`, `rm`, `mkfs`, `test` 명령이 있다.

같은 폴더의 [ex_sd](../ex_sd)는 섹터만 읽고 쓴다. 이 예제는 그 위에 FatFs R0.12c를 얹은 것이고, 카드를 다루는 부분은 `port_main.c`의 SD 절에 있고 **ex_sd의 것과 한 글자도 다르지 않다**. SPI와 SDIO 두 버스 모두 쓸 수 있다. `.ioc`에도 양쪽이 다 들어 있으므로 핀은 CubeMX가 쥐고 있고, `port_main.c`는 `main.c`의 `hspi2` 핸들과 `stm32f4xx_hal_msp.c`의 `HAL_SD_MspInit()`을 그대로 쓴다.

`port_main.c`에서 ex_sd와 다른 것은 로그 버퍼뿐이다 — 명령 하나가 여러 줄을 쏟아내므로 `pifLog_InitHeap(4096)`을 쓴다. 버스 기본값은 두 예제 모두 `SD_BUS_SDIO`다.

Arduino Due에도 같은 예제가 있다([arduino_due/ex_sd_fatfs](../../arduino_due/ex_sd_fatfs)). 두 보드가 FatFs를 카드에 잇는 데 쓰는 것은 **pif의 같은 파일 하나**, `pif/source/storage/pif_fatfs.c`다. 한때는 보드마다 `sd_diskio`를 한 벌씩 들고 있었는데 함수 본문이 같았고, 같을 수밖에 없는 이유 — `pif_sd`가 버스와 보드를 가리지 않는 얼굴을 갖고 있다는 것 — 가 바로 이 예제가 보여주려는 것이었다. 그래서 pif로 올렸다. 응용이 하는 일은 `pifFatfs_AttachSd(0, card)` 한 줄이다.

## 1. 층층이 무엇이 무엇을 하는가

```
app_main.c          ls / cat / write / rm / mkfs / test 명령
  ↓ f_open, f_read, f_write, f_readdir ...
ff.c (FatFs R0.12c) FAT12/16/32, 긴 파일 이름            ← pif-example/third_party/fatfs (공용, 손대지 않음)
  ↓ disk_read, disk_write, disk_ioctl, get_fattime
pif_fatfs.c         FatFs ↔ pif를 잇는 전부             ← pif가 준다. 보드·버스를 모른다
  ↓ pifSd_Read, pifSd_Write
pif_sd              카드의 공통 얼굴
  ↓
pif_sd_spi  또는  pif_sd_sdio
  ↓ act_select / act_transfer    또는   act_command / act_read / act_write
port_main.c         SPI2 또는 SDIO 레지스터               ← 보드마다 다른 유일한 파일
```

`pif_fatfs.c`에 버스를 묻는 `#if`가 하나도 없다는 점이 이 구조의 요점이다. 그래서 그 파일이 예제가 아니라 pif에 있을 수 있다.

## 2. 버스 고르기

[Core/Inc/app_port.h](Core/Inc/app_port.h)의 한 줄을 바꾸거나 컴파일러에 `-DSD_BUS=SD_BUS_SDIO`를 넘긴다. 핀 연결과 두 버스의 차이는 [ex_sd의 README](../ex_sd/README.md) 2·3장에 있다. 거기서 달라지는 것이 없으니, SDIO를 쓸 때 걸리는 것들도 그대로다:

- `main.c`의 `MX_SDIO_SD_Init()`은 `USER CODE BEGIN SDIO_Init 0`의 `return;`으로 막혀 있다. `HAL_SD_Init()`이 돌면 카드 식별을 둘이 하게 되고, 실패 시 `Error_Handler()`가 pif 시작 전에 보드를 멈춘다.
- 운용 클럭은 Debug 12MHz, Release 24MHz다. 폴링으로 FIFO를 퍼 나르는 루프가 `-O0`에서 24MHz를 못 따라간다.
- 하드웨어 흐름 제어는 ST errata(ES0287 2.3.1) 때문에 끈다.

| | SD_BUS_SPI | SD_BUS_SDIO |
|---|---|---|
| pif 모듈 | `pif_sd_spi` | `pif_sd_sdio` |
| 핀 | SCK PB10, MISO PC2, MOSI PC3, CS PB12 | PC8~PC12, PD2 |
| 클럭 | 21MHz | 24MHz |
| 플래시 / RAM | 39,080 / 7,884 B | 38,364 / 7,964 B |

플래시는 `text + data`, RAM은 `bss`다. STM32CubeIDE 1.16.1의 GNU Tools 14.3.rel1, 최적화 `-Os`로 쟀다. 여기에 힙에서 가져가는 로그 버퍼 4KB와 UART 송신 버퍼 256B가 더 붙는다. F411RE는 플래시 512KB, SRAM 128KB이니 여유가 많다.

FAT 한 겹이 [ex_sd](../ex_sd)보다 플래시 약 13KB, RAM 약 3.8KB를 더 쓴다. RAM 쪽은 `FATFS`(섹터 창 512B 포함), `FIL`(512B), `test`와 `mkfs`가 함께 쓰는 4KB 작업 버퍼다.

## 3. FatFs를 어디서 가져오는가

소스는 [pif-example/third_party/fatfs](../../third_party/fatfs)에 **한 벌만** 두고 모든 보드가 공유한다. 출처와 라이선스는 그 폴더의 README에 있다. `ff.c`는 한 글자도 고치지 않았다.

보드마다 다른 것은 설정 파일 [Core/Inc/ffconf.h](Core/Inc/ffconf.h) 하나뿐이다. 켜 둔 것:

- `_USE_LFN 1`, `_MAX_LFN 64` — 긴 파일 이름. PC가 쓴 이름을 그대로 읽는다. FatFs가 요구하는 `ff_convert()`와 `ff_wtoupper()`는 `pif_fatfs.c`가 준다(ASCII 범위만, 그 이유는 그 파일의 주석에).
- `_USE_STRFUNC 1` — `f_gets`와 `f_printf`. `cat`과 `write`가 이것으로 만들어졌다.
- `_USE_MKFS 1` — `mkfs yes`로 빈 카드를 포맷할 수 있다.
- `_FS_NORTC 0` — 파일 날짜를 pif의 시계에서 가져온다. `date` 명령으로 맞춘다.

프로젝트에는 `Core/fatfs`라는 링크 폴더로 들어온다 — pif 소스를 끌어오는 방식과 같다([.project](.project)의 `linkedResources`).

## 4. 명령

```
SD> mount
I card: SDHC/SDXC on SPI, 62333952 sectors (30436 MB)
I fs:   FAT32, cluster 32 KB, free 30418 MB

SD> date 2026/11/29 18:20
Date: 2026/11/29 18:20:00

SD> write HELLO.TXT pif on fatfs
I write: ok, HELLO.TXT is now 15 bytes

SD> ls
  d-hs-        0  2026-07-17 10:32  System Volume Information
  ----a       15  2026-11-29 18:20  HELLO.TXT
  ----a     6176  2026-10-18 21:41  a rather long file name from a pc.txt
I 3 entries, free 30418 MB

SD> cat HELLO.TXT
pif on fatfs

SD> test
I test: FATTEST.TXT, 32 KB
I   written in 142ms (230 KB/s), read back in 61ms (536 KB/s)
I   4096 bytes a write, longest 24800us
```

- `ls`는 **이름을 맨 뒤에** 둔다 — 리눅스 `ls`나 윈도우 `dir`과 같은 이유로, 이름이 아무리 길어도 앞쪽 열이 어긋나지 않는다. 앞의 다섯 자리는 FAT이 가진 속성이다: `d` 디렉터리, `r` 읽기 전용, `h` 숨김, `s` 시스템, `a` 보관. FAT에는 권한이 없으므로 `ls -l`의 첫 열과 모양만 같다.
- `write`는 파일 **끝에** 한 줄을 붙인다. `cat`은 앞의 64줄만 보여주므로 긴 파일에서는 붙인 줄이 화면에 안 나온다 — 아무 일도 안 일어난 것처럼 보이길래, `write`가 끝나고 파일 크기를 함께 찍는다.
- `cat`이 줄을 잃을 수 있다. 명령 하나는 로그 태스크의 한 차례 안에서 끝나므로, 그 사이에 UART가 로그 버퍼를 비울 틈이 없다. 버퍼에 안 들어가는 줄은 버려진다. 그래서 로그 버퍼를 4KB로 잡아 64줄이 들어가게 하고(조각 하나가 머리 3B + 줄 길이), 그래도 모자라면 `pifLog_DropCount()`로 세어 몇 줄을 잃었는지 말한다. 조용히 짧은 파일인 척하는 것이 가장 나쁘다.
- `date`를 안 맞추면 파일 날짜가 2000-01-01이 된다. FAT의 날짜 칸은 원래 현지 시각이라 시계를 그대로 넣는다.
- `test`는 한 번에 4096바이트씩 쓴다 — 로거가 버퍼를 비우는 모양새다. FatFs가 온전한 섹터는 카드로 바로 넘기므로, 그 덩어리가 섹터 쓰기 한 줄로 나간다. "longest"가 큰 것은 카드가 내부적으로 블록을 지우는 순간이다.
- 카드가 일할 동안 CPU가 잡혀 있으므로 그 사이 LED와 프롬프트가 멈춘다. `pifSd_` 함수들이 "마감이 있는 루프에서 부르지 말라"고 하는 이유가 이것이고, `f_read()`/`f_write()`도 그걸 그대로 물려받는다.

## 5. 카드가 어긋났을 때

FatFs는 매체 쪽 문제를 무엇이든 `FR_DISK_ERR` 하나로만 알려 준다. 그래서 이 예제는 그때 **카드가 그 단계에서 답한 것**을 함께 찍는다(`pif_sd`가 `_fail_step`/`_fail_resp`에 남겨 둔 것).

```
SD> test
I test: write FATTEST.TXT: disk error
I   card: write answered 0D: the card will not store it. Is the adapter locked? (pif_error=11)
```

같은 숫자가 버스에 따라 다른 것을 뜻하므로 [app_main.c](Core/Src/app_main.c)의 `_printCardFail()`이 둘을 갈라 읽는다.

**SPI일 때** — `_fail_resp`는 R1 바이트, 또는 카드가 받지 않은 섹터의 data response다.

| 답 | 뜻 |
|---|---|
| CMD0에 `FF` | 아무 대답이 없다. 카드나 배선이 없는 것 |
| CMD0에 `FE` | 카드가 MISO를 붙잡고 놓지 않는다. 쓰기 도중에 멈춘 카드이고, 클럭을 더 줘도 안 풀린다 — **전원을 내렸다 올려야 한다** |
| ACMD41에 `01` | 카드는 있는데 아직 전원이 올라오는 중 |
| write에 `0B` | 섹터가 온전히 도착하지 못했다. 클럭이나 배선 |
| write에 `0D` | 카드가 저장을 거부했다. 어댑터의 잠금 스위치가 대표적 |

**SDIO일 때** — `_fail_resp`는 SD 규격의 카드 상태 워드다. `WP_VIOLATION`(bit 26), `COM_CRC_ERROR`(bit 23), `ILLEGAL_COMMAND`(bit 22) 같은 비트를 이름으로 풀어 준다.

## 6. 빌드

STM32CubeIDE에서 폴더를 열면 된다. 명령줄로는:

```
cd Debug && make -j4 all
```

`Debug/`의 makefile 조각은 IDE가 만든 것인데, `Core/fatfs/subdir.mk`만 손으로 썼다 — 컴파일러 옵션은 다른 조각에서 그대로 가져왔다. IDE에서 한 번 빌드하면 IDE가 다시 만든다.

`ex_sd.ioc` 대신 [ex_sd_fatfs.ioc](ex_sd_fatfs.ioc)를 쓴다. CubeMX가 SPI2와 그 핀을 갖고 있고 `port_main.c`는 `main.c`의 `hspi2` 핸들을 그대로 쓰므로, CubeMX에서 핀을 옮기면 이 예제에도 따라 옮겨진다.
