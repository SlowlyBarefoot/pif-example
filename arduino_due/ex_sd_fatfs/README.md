# ex_sd_fatfs

SD/microSD 카드의 **FAT 파일 시스템**을 터미널에서 다루는 예제다. 마운트하고, 디렉터리를 보고, 파일을 쓰고 읽고 지우고, 포맷하고, 처리량을 재 본다.

pif는 파일 시스템을 품지 않는다. `pif_sd`가 카드를 512바이트 섹터로 보여 주고, 그 위에 [FatFs](../../third_party/fatfs)를 얹는 데 필요한 것은 **섹터를 읽고 쓰는 함수 몇 개**뿐이다. 그 몇 개가 pif의 `pif_fatfs.c`(약 130줄)에 들어 있으므로, 이 예제가 직접 만드는 연결부는 없다. `pif_conf.h`에 `PIF_USE_FATFS`를 켜고 `pifFatfs_AttachSd(0, card)`로 드라이브에 카드를 붙이면 끝이다.

```
app_main.cpp            CLI: mount / ls / cat / write / rm / free / mkfs / test / date
      |
    FatFs               f_mount, f_open, f_read, f_write, ... (third_party/fatfs)
      |
pif_fatfs.c             disk_read, disk_write, disk_ioctl, get_fattime  <- pif가 주는 연결부
      |
    PifSd               pifSd_Read() / pifSd_Write()
      |
pif_sd_spi -> SPI0 (ICSP 헤더)
```

섹터 계층만 보고 싶으면 [ex_sd](../ex_sd)가 더 단순하다. 이 예제는 그 위에 FAT을 한 겹 올린 것이다.

## 1. 연결

[ex_sd](../ex_sd)와 똑같다. `port_main.cpp`의 SD 연결부도 같은 코드다.

| 카드 | Due 핀 | SAM3X8E |
|---|---|---|
| MISO (DO) | ICSP 1번 (= 74) | PA25 |
| MOSI (DI) | ICSP 4번 (= 75) | PA26 |
| SCK (CLK) | ICSP 3번 (= 76) | PA27 |
| CS | **D9** | PC21 |
| VCC | 3.3V | |
| GND | GND | |

**Due의 SPI는 D11/D12/D13에 없다**(Uno와 다르다). 6핀 ICSP 헤더에만 나온다. 그리고 **Due의 모든 핀은 3.3V다** — 5V 레벨 시프터가 달린 "Arduino SD 쉴드"류는 3.3V에서 시프터가 동작하지 않는 일이 흔하니, 3.3V 직결용 microSD 브레이크아웃이 확실하다.

## 2. 파일 시스템을 올리는 데 필요한 것

FatFs가 매체에 요구하는 것은 `diskio.h`에 선언된 함수들이다. pif의 `pif_fatfs.c`가 그걸 `pifSd_` 함수로 답한다. 응용이 할 일은 `pifFatfs_AttachSd(0, card)`로 드라이브 번호에 카드를 알려 주는 것뿐이고, 카드를 깨우는 일은 `f_mount()`가 `disk_initialize()`를 거쳐 알아서 한다.

| FatFs가 부르는 것 | `pif_fatfs.c`가 하는 일 |
|---|---|
| `disk_status` | 시작된 카드가 있나 (`_type != PIF_SDT_NONE`) |
| `disk_initialize` | `pifSd_Start()` — 카드를 깨우고 종류·용량을 알아낸다 |
| `disk_read` | `pifSd_Read(card, sector, buff, count)` 한 줄 |
| `disk_write` | `pifSd_Write(card, sector, buff, count)` 한 줄 |
| `disk_ioctl` | 섹터 수(`_sectors`), 섹터 크기(512), 동기화 |
| `get_fattime` | `pif_datetime` — `date` 명령(`pifLog_CmdDate`)이 맞춰 주는 시계 |
| `ff_convert`, `ff_wtoupper` | 긴 이름의 코드 페이지 변환 (아래) |

`disk_read`/`disk_write`가 그대로 `pifSd_Read`/`pifSd_Write`인 이유는 둘의 계약이 같기 때문이다 — 512바이트 섹터, 시작 섹터와 개수, 성공/실패. **`pif_fatfs.c`는 카드가 어느 버스에 있는지 모른다.** 그래서 핀이 있는 보드는 이 파일을 한 글자도 고치지 않고 `pif_sd_sdio` 위에서 돌아가고, 실제로 [nucleo_f411re/ex_sd_fatfs](../../nucleo_f411re/ex_sd_fatfs)가 같은 파일을 그대로 쓴다.

`CTRL_SYNC`가 그냥 `RES_OK`인 것도 pif 쪽 계약 덕이다. `pifSd_Write()`는 카드가 **저장을 끝낼 때까지** 기다린 뒤 돌아오므로, 따로 비울 캐시가 없다.

### 설정과 긴 파일 이름

FatFs 소스는 [`third_party/fatfs`](../../third_party/fatfs)에 업스트림 그대로 있고, 모든 보드가 공유한다. 설정은 **예제 폴더의 `ffconf.h`**가 가진다(`pif_conf.h`와 같은 방식). 그래서 보드마다 다르게 정할 수 있다.

긴 파일 이름을 켰다(`_USE_LFN 1`, `_MAX_LFN 64`). 업스트림은 이때 `option/ccsbcs.c`로 코드 페이지와 유니코드 대문자 표를 가져오는데, 그 두 표는 여기 없다. 이 예제가 쓰는 이름은 ASCII이고 0x80 아래에서는 코드 페이지와 유니코드가 같으므로, `pif_fatfs.c`가 ASCII 범위만 변환하는 `ff_convert()`/`ff_wtoupper()`를 준다(표를 제대로 쓰고 싶으면 `PIF_FATFS_NO_CONVERT`로 끄고 업스트림 것을 넣으면 된다). PC에서 0x7F를 넘는 바이트가 든 이름으로 넣은 파일은 8.3 별칭으로 보이는데, `ls`가 덜 예쁜 것뿐이다.

## 3. Sloeber 프로젝트

`.project`가 pif 파일 30개(헤더 15, 소스 15)를 `PARENT-3-PROJECT_LOC/pif/...`로, FatFs 4개를 `PARENT-2-PROJECT_LOC/third_party/fatfs/...`로 링크한다. 그러니 **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`d:/github/pif-example`와 `d:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 COM 포트로 바꾼다.
3. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, 코어, variant, `libraries/SPI/src`, `../../../pif/include`, `../../third_party/fatfs`.
4. CLI를 쓰므로 `pif_conf.h`에 **`PIF_LOG_COMMAND`**가 켜져 있고, UART 수신 태스크가 `port_main.cpp`에 붙어 있다. `PIF_LOG_LINE_SIZE`는 128로 올렸다 — `ls` 한 줄이 고정 36자에 이름이 붙는 꼴이라, `_MAX_LFN`(64)까지 가면 기본값 80으로는 잘린다.
5. 포맷 문자열은 C의 printf가 아니라 `pif_PrintFormat()`이 해석한다. `%d %u %x %X %b %c %s %f`와 폭·`0`·`.`·`l`을 지원하고 **`-` 플래그는 없다.** `%s`는 폭 안에서 이미 좌측 정렬되므로 `-`가 필요하지도 않다. 모르는 변환자는 인자를 소비하지 않고 넘어가므로, 뒤따르는 인자가 전부 한 칸씩 밀린다.

직접 빌드한다면 필요한 소스는 이것이다.

```
pif-example/third_party/fatfs/  ff.c
pif/source/core/                pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                                pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c pif_dlist.c
pif/source/communication/       pif_uart.c pif_transport.c
pif/source/display/             pif_led.c
pif/source/monitor/             pif_collect_signal.c
pif/source/storage/             pif_sd.c pif_sd_spi.c
```

## 4. 써 보기

Programming 포트를 115200bps로 연다. L LED가 0.5초마다 깜박이고 `SD>` 프롬프트가 나온다. `help`로 목록을 본다.

| 명령 | 하는 일 |
|---|---|
| `mount` | 카드를 다시 깨우고 마운트한다. 종류·용량·FAT 종류·클러스터·남은 공간을 보여 준다. 카드를 바꿔 끼운 뒤에 이걸 친다 |
| `ls [path]` | 디렉터리. 속성, 크기, `get_fattime()`이 찍은 날짜, 그리고 이름 |
| `cat <file>` | 텍스트 파일을 찍는다 (64줄에서 멈춘다) |
| `write <file> [text]` | 파일 끝에 한 줄 덧붙인다. 없으면 만든다. 텍스트를 안 주면 시각을 쓴다 |
| `rm <file>` | 지운다 |
| `free` | 남은 공간 |
| `mkfs yes` | **카드를 FAT32로 포맷한다. 들어 있던 것은 다 없어진다.** `yes`를 붙여야 실행된다 |
| `test [KB]` | `FATTEST.TXT`에 텍스트 줄을 쓰고 읽어 비교한다. 기본 32KB |
| `date [<yyyy/mm/dd> [hh:mm[:ss]]]` | 시계. 파일에 찍히는 날짜가 이것이다. pif_log의 내장 명령 `pifLog_CmdDate`를 그대로 쓴다 |

빈 카드로 시작하는 흐름은 이렇다.

```
SD> mount
I no FAT file system (try: mkfs yes)

SD> mkfs yes
I mkfs: working, this takes a while
I mkfs: ok
I card: SDHC/SDXC on SPI, 62333952 sectors (30436 MB)
I fs:   FAT32, cluster 32 KB, free 30418 MB

SD> date 2026/11/29 14:30
Date: 2026/11/29 14:30:00

SD> write hello.txt pif on fatfs
I write: ok

SD> ls
  d-hs-        0  2026-07-17 10:32  System Volume Information
  ----a       15  2026-11-29 14:30  HELLO.TXT
  ----a     6176  2026-10-18 21:41  a rather long file name from a pc.txt
I 3 entries, free 30418 MB

SD> cat hello.txt
pif on fatfs

SD> test
I test: FATTEST.TXT, 32 KB
I   written in 142ms (230 KB/s), read back in 61ms (536 KB/s)
I   4096 bytes a write, longest 24800us
```

- `ls`는 **이름을 맨 뒤에** 둔다 — 리눅스 `ls`나 윈도우 `dir`과 같은 이유로, 이름이 아무리 길어도 앞쪽 열이 어긋나지 않는다.
  앞의 다섯 자리는 FAT이 가진 속성이다: `d` 디렉터리, `r` 읽기 전용, `h` 숨김, `s` 시스템, `a` 보관. FAT에는 권한이 없으므로 `ls -l`의 첫 열과 모양만 같다.
- `write`는 파일 **끝에** 한 줄을 붙인다. `cat`은 앞의 64줄만 보여주므로 긴 파일에서는 붙인 줄이 화면에 안 나온다 — 아무 일도 안 일어난 것처럼 보이길래, `write`가 끝나고 파일 크기를 함께 찍게 했다.
- `cat`이 줄을 잃을 수 있다. 명령 하나는 로그 태스크의 한 차례 안에서 끝나므로, 그 사이에 UART가 로그 버퍼를 비울 틈이 없다. 버퍼에 안 들어가는 줄은 버려진다. 그래서 로그 버퍼를 4KB로 잡아 64줄이 들어가게 하고(조각 하나가 머리 3B + 줄 길이), 그래도 모자라면 `pifLog_DropCount()`로 세어 몇 줄을 잃었는지 말한다. 조용히 짧은 파일인 척하는 것이 가장 나쁘다.
- `date`를 안 맞추면 파일 날짜가 2000-01-01이 된다. FAT의 날짜 칸은 원래 현지 시각이라 시계를 그대로 넣는다.
- `test`는 한 번에 4096바이트씩 쓴다 — 로거가 버퍼를 비우는 모양새다. FatFs가 온전한 섹터는 카드로 바로 넘기므로, 그 덩어리가 섹터 쓰기 한 줄로 나간다. "longest"가 큰 것은 카드가 내부적으로 블록을 지우는 순간이다.
- 카드 쪽이 어긋나면 FatFs는 무엇이든 `FR_DISK_ERR` 하나로만 알려 준다. 그래서 이 예제는 그때 **카드가 그 단계에서 답한 바이트**를 함께 찍는다(`pif_sd`가 `_fail_step`/`_fail_resp`에 남겨 둔 것).
  카드를 못 찾는 쪽도 두 갈래다 — `FF`는 아무 대답이 없는 것(카드나 배선이 없음)이고, `FE`는 카드가 MISO를 붙잡고 놓지 않는 것(쓰기 도중에 멈춘 카드)이다. 뒤쪽은 클럭을 더 줘도 풀리지 않고 전원을 내렸다 올려야 한다.
  쓰기라면 그 바이트가 섹터의 data response여서 원인이 갈린다 — `0B`은 섹터가 온전히 도착하지 못한 것(클럭이나 배선), `0D`은 카드가 저장을 거부한 것(어댑터의 잠금 스위치가 대표적), `FF`나 `00`은 아예 대답이 없는 것이다.
  ```
  SD> test
  I test: write FATTEST.TXT: disk error
  I   card: write answered 0D: the card will not store it. Is the adapter locked? (pif_error=11)
  ```
- 카드가 일할 동안 CPU가 잡혀 있으므로 그 사이 LED와 프롬프트가 멈춘다. `pifSd_` 함수들이 "마감이 있는 루프에서 부르지 말라"고 하는 이유가 이것이고, `f_read()`/`f_write()`도 그걸 그대로 물려받는다.

## 5. 크기

| | 플래시 | RAM (bss) |
|---|---|---|
| [ex_sd](../ex_sd) (섹터만) | 28,804 B | 4,120 B |
| ex_sd_fatfs | **47,240 B** | **8,156 B** |

표의 RAM은 bss만이다. 여기에 힙에서 가져가는 것이 더 있다 — 로그 버퍼 4KB(`pifLog_InitHeap`)와 UART 송신 버퍼 256B.

FAT 한 겹이 플래시 약 18KB, RAM 약 4KB다. RAM 쪽은 `FATFS`(섹터 창 512B 포함), `FIL`(512B), `test`와 `mkfs`가 함께 쓰는 4KB 작업 버퍼, 그리고 128바이트로 키운 로그 줄 버퍼다. Due는 플래시 512KB, SRAM 96KB이니 여유가 많다.

`ffconf.h`에서 줄일 여지는 이렇다 — `_USE_MKFS 0`(포맷 포기), `_USE_STRFUNC 0`(`cat`/`write`를 직접 구현), `_USE_LFN 0`(8.3만), `_FS_TINY 1`(`FIL`마다 512B 대신 `FATFS`의 창을 공유).

## 6. 검증한 범위

Sloeber의 arm-none-eabi-gcc 4.8.3으로 `-Wall -Wextra` 경고 없이 컴파일되고, 코어·variant·libsam과 함께 완전한 펌웨어로 링크된다(미해결 심볼 없음). FatFs API(`f_mount`·`f_mkfs`·`f_gets`·`f_printf` 등 12개)와 연결부(`disk_read` 등 8개)가 실제 이미지에 들어갔는지 심볼로 확인했다.

**실제 카드로는 시험하지 않았다.** 4장의 출력과 숫자는 형식을 보여 주는 예시이고 측정값이 아니다.
