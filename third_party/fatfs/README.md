# FatFs R0.12c

FAT 파일 시스템. pif는 파일 시스템을 품지 않으므로, SD 카드 위에 FAT을 올리는 예제가 이것을 쓴다.

여기 있는 파일은 **업스트림 그대로**다. 보드별 설정은 각 예제가 자기 폴더에 `ffconf.h`로 가진다(`pif_conf.h`, `lv_conf.h`와 같은 방식). 그래서 보드마다 볼륨 수나 긴 파일 이름 같은 것을 따로 정할 수 있다.

| 파일 | |
|---|---|
| `ff.c`, `ff.h` | 파일 시스템 |
| `diskio.h` | 매체가 구현해야 하는 함수의 선언 |
| `integer.h` | 정수 타입 |
| `00readme.txt`, `00history.txt` | 업스트림 문서 |

- 출처: STM32Cube_FW_F4 V1.28.3의 `Middlewares/Third_Party/FatFs/src`. 원본은 http://elm-chan.org/fsw/ff/
- `ffconf.h`는 여기 **없다.** 예제 폴더에 있다.

## 쓰는 쪽이 할 일

`diskio.h`의 함수를 매체에 맞게 구현해 주면 된다. SD 카드라면 `pifSd_Read()`/`pifSd_Write()`로 연결하는 60줄 정도다.

| 함수 | |
|---|---|
| `disk_status`, `disk_initialize` | 카드가 있는지, 깨우기 |
| `disk_read`, `disk_write` | 섹터 읽기·쓰기 |
| `disk_ioctl` | 섹터 수, 섹터 크기, 동기화 |
| `get_fattime` | 파일에 찍을 시각 |
| `ff_convert`, `ff_wtoupper` | `_USE_LFN`이 0이 아닐 때만 |

이 함수들은 pif가 `pif/source/storage/pif_fatfs.c`에 갖고 있다. `pif_conf.h`에 `PIF_USE_FATFS`를 켜고 `pifFatfs_AttachSd(0, card)`로 드라이브에 카드를 붙이면 된다. 보기: [`arduino_due/ex_sd_fatfs`](../../arduino_due/ex_sd_fatfs).

## 라이선스

FatFs 라이선스(BSD 계열), Copyright (C) 2017, ChaN, all right reserved. 전문은 `ff.c` 맨 위에 있다. 소스를 재배포할 때 그 고지를 그대로 두어야 한다. pif-example의 예제들과 함께 쓰는 데 문제가 없다.
