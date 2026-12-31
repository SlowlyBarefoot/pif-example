# ex_gy91

GY-91 보드를 I2C로 붙여 **자이로·가속도·지자기·기압**을 읽는 예제다. 한 보드에 칩이 둘 올라가 있다 — InvenSense MPU-6500 계열과 Bosch BMP280 — 그리고 MPU 안에 Asahi Kasei AK8963이 한 번 더 들어 있어 흔히 10-DOF로 팔린다.

이 예제의 요점은 센서값이 아니라 **보드에 무슨 칩이 들었는지를 보드가 직접 말하게 하는 것**이다. GY-91이라는 이름 하나로 세 가지가 팔린다.

| WHO_AM_I | 칩 | 지자기 |
|---|---|---|
| 0x70 | MPU-6500 | **없다** |
| 0x71 | MPU-9250 | AK8963 |
| 0x73 | MPU-9255 | AK8963 |

"MPU9250"이라 적혀 온 보드가 열에 몇은 **MPU-9255**(0x73)다. 둘은 레지스터가 사실상 같아서 드라이버는 그대로 돌지만, WHO_AM_I를 0x71로 못박아 둔 라이브러리는 그 자리에서 거절한다. 반대로 **MPU-6500**이 올라온 보드는 아무리 설정해도 지자기가 나오지 않는데, 그것은 고장이 아니라 패키지 안에 AK8963이 없는 것이다. 보드만 보고는 어느 쪽인지 알 수 없으므로, 띄우자마자 물어보는 편이 빠르다.

```
app_main.cpp     _probe()      설정 전에 WHO_AM_I와 BMP280의 ID를 묻는다
                 _printIdent() 올라온 뒤에 무엇이 되었는지 말한다
      |
  PifGy91        (pif/include/sensor/imu/pif_gy91.h)
      |   _mpu     PifMpu6500    자이로 + 가속도
      |   _aux     PifMpu6500Aux MPU의 보조 I2C 버스 위의 장치
      |   _ak8963  PifAk8963     그 버스에 매달린 지자기 (9250/9255에만)
      |   _bmp280  PifBmp280     기압
      |
  PifI2cPort
      |
port_main.cpp: Wire 또는 i2c.c(TWI)
      |
GY-91   SDA/SCL
```

## 1. 연결

GY-91에는 3.3V 레귤레이터가 달려 있어 **VIN에 5V를 넣어도 된다.** 다만 레벨 시프터는 없어서 SDA/SCL은 3.3V 신호다. Due가 3.3V 보드라 그대로 맞는다. 3V3 핀에 3.3V를 바로 넣어도 되지만, 그때는 VIN을 비워 두어야 한다.

| GY-91 | Due 핀 | 비고 |
|---|---|---|
| VIN | **5V** | 또는 3V3 핀에 3.3V. 둘 중 하나만 |
| GND | GND | |
| SCL | **21** | |
| SDA | **20** | |
| SDO | — | 주소 선택. 2장 |
| NCS | **3.3V** | I2C를 쓰려면 HIGH |
| CSB | **3.3V** | I2C를 쓰려면 HIGH |

- 풀업은 보드에 달려 있다.
- **NCS와 CSB가 I2C의 관문이다.** NCS는 MPU의, CSB는 BMP280의 칩 선택이고, 둘 다 LOW로 떨어지면 그 칩은 SPI로 알아듣는다. 보드에 따라 풀업이 있기도 없기도 하므로, 한쪽 칩만 대답하지 않는다면 먼저 이 두 핀을 보라 — 대개 CSB가 떠 있다.
- 자석과 철은 지자기를 밀어낸다. 스피커, 모터, 전류가 흐르는 굵은 선 옆에 두지 말 것.

## 2. 주소

GY-91은 두 칩의 주소 핀을 **SDO 한 핀에** 묶어 둔다(SPI에서 둘이 MISO를 나눠 쓰기 때문이다). 그래서 주소가 따로 움직이지 않는다.

| SDO | MPU | BMP280 |
|---|---|---|
| LOW(기본) | **0x68** | **0x76** |
| HIGH | 0x69 | 0x77 |

`app_main.cpp` 맨 위의 두 줄이 그것이다.

```c
#define IMU_ADDR		MPU6500_I2C_ADDR(0)
#define BARO_ADDR		BMP280_I2C_ADDR(0)
```

`(0)`을 `(1)`로 바꾸면 각각 0x69와 0x77이 된다. 한 버스에 GY-91을 둘 달 때 쓴다. 무엇이 보이는지 모르겠으면 옆 폴더의 [ex_i2c_scan](../ex_i2c_scan)을 먼저 돌려 보라.

## 3. 지자기는 호스트 버스에 없다

MPU-9250과 MPU-9255는 **한 패키지 안에 다이가 둘**이다. 하나가 MPU-6500이고 다른 하나가 AK8963인데, AK8963은 호스트가 보는 버스에 붙어 있지 않다. MPU 안에 I2C 마스터가 하나 더 있고, AK8963은 **그 보조 버스**에 0x0C로 매달려 있다.

그래서 길이 두 갈래다.

- **설정할 때**는 보조 마스터의 **슬레이브 4**를 쓴다. 한 번에 레지스터 하나를 읽거나 쓰고 끝날 때까지 기다리는 물건이라, 그것이 곧 레지스터 접근이다. `pif_mpu6500_aux`가 이것을 `PifDeviceReg` 하나로 포장해서 `pifAk8963_Config()`에 넘긴다. AK8963 드라이버는 자기가 I2C 위에 있는지 SPI 위에 있는지 몰라도 된다.
- **측정값을 받을 때**는 **슬레이브 0**을 쓴다. 한 샘플마다 AK8963의 ST1부터 ST2까지 8바이트를 MPU의 외부 센서 레지스터로 퍼 온다. `pifGy91_ReadMag()`는 그것을 호스트 버스에서 한 번에 읽는다.

접근 한 번에 MPU 레지스터를 네댓 번 건드리는 슬레이브 4는 설정에는 맞고 샘플에는 맞지 않는다. 그래서 둘을 나눠 쓴다.

흔히 쓰는 **바이패스**(`BYPASS_EN`)는 쓰지 않는다. 바이패스는 MPU의 두 버스를 그냥 이어 붙여 AK8963을 호스트 버스에 0x0C로 드러내는 방법인데, SPI로 붙인 보드에서는 쓸 수 없고 보조 마스터와 함께 켜 둘 수도 없다. 보조 마스터만 쓰면 I2C든 SPI든 같은 코드가 된다.

`_printIdent()`가 AK8963의 WIA를 굳이 한 번 읽는 이유가 여기 있다. **0x48이 돌아왔다는 것은 MPU를 지나 AK8963까지 길이 뚫렸다는 뜻**이고, 그것이 열리지 않으면 지자기는 영영 0이다.

## 4. 무엇을 하나

`portSetup()`은 로그와 LED와 I2C 포트를 세운다. 센서는 `appSetup()`에서 만든다.

```c
param.imu = GY91_IMU_AUTO;		// 칩이 스스로 말하게 한다
param.mpu6500_smplrt_div = 9;					// 1kHz / (1 + 9) = 100Hz
param.mpu6500_dlpf_cfg = MPU6500_DLPF_CFG_41HZ;
param.mpu6500_gyro_fs_sel = MPU6500_GYRO_FS_SEL_2000DPS;
param.mpu6500_accel_fs_sel = MPU6500_ACCEL_FS_SEL_8G;
param.mpu6500_i2c_mst_clk = MPU6500_I2C_MST_CLK_400KHZ;
param.ak8963_mode = AK8963_MODE_CONTINUOUS_2;	// 100Hz
param.ak8963_output_bit = AK8963_BIT_16;
param.bmp280_osrs_p = BMP280_OSRS_P_X16;
param.bmp280_osrs_t = BMP280_OSRS_T_X2;
param.bmp280_read_period = 2000;
param.bmp280_evt_read = _evtBaroRead;
pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &g_i2c_port, IMU_ADDR, BARO_ADDR, NULL, &param, &s_imu_sensor);
```

`GY91_IMU_AUTO`가 이 예제의 기본값이다. 드라이버가 WHO_AM_I를 읽어 셋 중 무엇인지 정하고, **MPU-6500이면 지자기 설정을 아예 건너뛴다.** 여기에 `GY91_IMU_MPU9250` 같은 값을 직접 적으면 그 칩이라고 치고 몰아붙인다 — WHO_AM_I가 다르면 경고 한 줄을 남기고 계속 간다. 엉뚱한 값을 답하는 복제품을 위한 길이다.

`param.ak8963_mode`를 0으로 두면 AK8963 드라이버가 자기 기본값(100Hz, 16비트)으로 남긴다. **스스로 반복 측정하는 모드가 아니면 외부 센서 레지스터가 갱신되지 않는다**는 점만 지키면 된다.

`pifGy91I2c_Init()`은 MPU를 리셋하는 데 **CPU를 100ms 붙잡는다.** AK8963 리셋이 또 조금 더 쓴다. 태스크가 아니라 `appSetup()`에 있는 이유다.

### 칩을 묻는 두 자리

```c
static BOOL _probe()		// 아무것도 설정하기 전에, 임시 장치로
static void _printIdent()	// 올라온 뒤에, 결론을
```

`_probe()`는 `pifGy91I2c_Init()`이 할 일을 미리 하는 것이 아니다. **"init 실패" 한 줄로는 구분되지 않는 세 가지를 갈라 주는 것**이 목적이다.

| 증상 | 로그 |
|---|---|
| 버스에 아무것도 없다 | `IMU: nothing answers at 68h. Check the wiring, and AD0.` |
| 뭔가 있는데 이 계열이 아니다 | `IMU: not a chip of the MPU-6500 family. Expected 70h, 71h or 73h.` |
| 기압계 자리에 BME280이 있다 | `Baro @76h: ID=60h, not the 58h of a BMP280 (a BME280 reads 60h)` |

BMP280의 ID 레지스터는 **`pifBmp280_Config()`가 보지 않는다.** 그래서 BME280(0x60)을 꽂아도 드라이버는 군말 없이 돈다 — 기압과 온도 레지스터가 같은 자리에 있기 때문이고, 습도만 못 읽을 뿐이다. 이 예제가 ID를 직접 읽어 경고만 하고 계속 가는 것은 그래서다.

### 실패한 설정이 말을 하게 하기

`appSetup()`이 FALSE를 돌려주면 `pif_Init()`은 `pif_Exit()`으로 **태스크를 전부 지운다.** 로그는 UART 송신 태스크로만 나가므로, 그 직전에 찍은 진단 줄은 버퍼에 남은 채 영영 나오지 않는다. 옆 예제들에서 **설정이 실패하면 화면이 통째로 비는** 이유가 이것이다.

그래서 이 예제는 나가는 길마다 `_fail()`을 거친다.

```c
static BOOL _fail()
{
	pifLog_SendAndExit();	// 버퍼를 UART에 밀어 넣고 다 나갈 때까지 기다린다
	return FALSE;
}
```

같은 이유로 `port_main.cpp`의 로그 송신 버퍼가 **256바이트가 아니라 1024바이트**다. 칩에 대해 하는 말이 전부 태스크가 돌기 전에 쓰이므로, 그 전부가 버퍼에 들어가야 한다. 512로는 보드가 경고 한 줄을 끌었을 때 끝이 잘렸다.

## 5. 결과 보기

Programming 포트를 115200bps로 연다. L LED는 0.5초마다 깜박이는 **하트비트**다.

```
****************************************
***              ex_gy91             ***
***       Dec 28 2026 23:02:34       ***
****************************************

00.000 T 00/01/01 00:00
00.000 I IMU  @68h: WHO_AM_I=73h -> MPU-9255
00.000 I Baro @76h: ID=58h -> BMP280
00.100 I GY91 Ident: 73h
00.110 I AK8963 scale: X=1.125000 Y=1.000000 Z=0.750000
00.110 I GY-91: MPU-9255, with a magnetometer
00.110 I Mag  @Ch on the aux bus: WIA=48h -> AK8963
00.110 I Task=4/6 Timer=0/1
```

위의 두 줄이 `_probe()`, 아래 두 줄이 `_printIdent()`다. 가운데 두 줄(`GY91 Ident`, `AK8963 scale`)은 드라이버가 스스로 찍는다. `AK8963 scale`은 퓨즈 ROM에 구워져 나온 축별 보정값이라 **개체마다 다르다** — 1.0 근처의 서로 다른 세 수가 나오면 정상이고, 셋 다 딱 1.0이면 퓨즈 ROM을 못 읽은 것이다.

그 다음부터는 0.5초마다 한 줄씩 돌아간다.

```
	X		Y		Z
GyroR:	256.000000	-256.000000	128.000000
GyroN:	15.633587	-15.633587	7.816793
AccelR:	100.000000	0.000000	4096.000000
AccelN:	0.024414	0.000000	1.000000
Baro Temp : 25.07 DegC
Baro : 1006.53 hPa, 202.147908 m
MagR:	1125.000000	2000.000000	2250.000000
MagN:	1.687500	3.000000	3.375000
IMU Temp : 28.65 DegC
```

| 줄 | 뜻 |
|---|---|
| `GyroR` / `AccelR` / `MagR` | 장치가 준 **그대로**의 수(LSB) |
| `GyroN` / `AccelN` / `MagN` | 물리 단위로 **환산한** 값. 도/초, g, Gauss |
| `IMU Temp` | MPU 안의 온도계. 주변 온도보다 몇 도 높게 나오는 것이 정상이다 |
| `Baro` | 2초마다. 기압(hPa)과 그것으로 계산한 고도(m) |

**`Baro`의 고도는 `SEA_LEVEL`에 달려 있다.** `app_main.cpp`의 `#define SEA_LEVEL 1031`은 해면 기압을 hPa로 적은 것이고, 기본값은 아무 데나 맞지 않는다. 지금 있는 자리의 고도를 알고 있다면, 나오는 기압과 함께 기상청의 해면기압에 맞춰 이 수를 고치면 고도가 맞아 들어간다. 1hPa가 대략 8m다.

MPU-6500 보드에서는 지자기 두 줄이 이렇게 바뀐다. 매번 에러를 찍는 대신이다.

```
Mag:	none (MPU-6500)
```

`No new sample`은 **에러가 아니다.** AK8963은 100Hz로 자기 속도로 재고 MPU는 그것을 샘플마다 퍼 오는데, 읽으러 간 순간에 새 측정이 없으면 ST1의 DRDY가 서 있지 않다. 계속 그렇다면 3장의 WIA 줄을 보라.

## 6. Sloeber 프로젝트

이 폴더는 Sloeber 프로젝트다. `.project`가 필요한 pif 파일(헤더 25개, 소스 24개)을 `PARENT-3-PROJECT_LOC/pif/...`로 링크하므로, **이 저장소 옆에 `pif` 저장소가 있어야 한다**(`f:/github/pif-example`와 `f:/github/pif`처럼).

1. Sloeber에서 Import → Existing Projects into Workspace로 이 폴더를 가져온다.
2. 보드: **Arduino Due (Programming Port)**. `.sproject`의 `UPLOAD.PORT`는 자기 포트로 바꾼다.
3. 별도 라이브러리는 필요 없다. **Wire**는 Due 코어에 들어 있고 `.project`가 그것을 링크한다.
4. include 경로는 `.cproject`에 들어 있다: 프로젝트 폴더, `libraries/Wire/src`, `../../../pif/include`, 그리고 `..`(옆 폴더의 `i2c.h`).

직접 빌드한다면 필요한 pif 소스는 이것이다.

```
pif/source/core/          pif.c pif_log.c pif_obj_array.c pif_ring_buffer.c
                          pif_task.c pif_task_manager.c pif_timer.c pif_timer_manager.c
pif/source/communication/ pif_device_reg.c pif_i2c.c pif_spi.c pif_transport.c pif_uart.c
pif/source/display/       pif_led.c
pif/source/sensor/baro/   pif_bmp280.c pif_bmp280_i2c.c
pif/source/sensor/imu/    pif_gy91.c pif_gy91_i2c.c pif_imu_sensor.c
                          pif_mpu6500.c pif_mpu6500_aux.c pif_mpu6500_i2c.c
pif/source/sensor/mag/    pif_ak8963.c pif_ak8963_i2c.c
```

I2C는 두 갈래로 되어 있다. `app_port.h`의 `USE_I2C_WIRE`를 주석 처리하면 Wire 대신 이 폴더 옆의 `i2c.c`(Atmel TWI 드라이버)를 쓴다. 그때는 `.project`가 이미 링크해 둔 `i2c.c`/`i2c.h`가 쓰인다. Wire 쪽에서는 32바이트 버퍼 때문에 `max_transfer_size`를 걸어 두는데, 이 예제가 한 번에 읽는 가장 긴 것이 BMP280의 보정값 24바이트라 어느 쪽이든 들어간다.

## 7. SPI로 붙이려면

`pif_gy91_spi`가 있다. 바꿀 자리는 `appSetup()` 한 군데다.

```c
pifGy91Spi_Init(&s_gy91, PIF_ID_AUTO, &g_spi_port, &imu_context, &baro_context, &param, &s_imu_sensor);
```

보드가 칩 선택을 둘 내 주므로(MPU는 NCS, BMP280은 CSB) 컨텍스트도 둘이다. 지자기는 SPI에서도 **같은 길**로 온다 — 보조 I2C 마스터를 MPU가 스스로 몰기 때문에 호스트 버스에는 AK8963의 흔적이 없다. 3장이 바이패스를 쓰지 않는 이유가 이것이다.

SPI 클럭은 설정 중에는 1MHz(`PIF_GY91_SPI_INIT_HZ`), 그 뒤에는 20MHz(`PIF_GY91_SPI_HZ`)다. MPU-6500 계열은 설정 레지스터를 1MHz까지만 보장한다.

## 8. 검증한 범위

**실제 GY-91과 실제 Due로는 시험하지 않았다.** 이 환경에 ARM 툴체인도 보드도 없다.

대신 호스트에서 이렇게 확인했다.

- `app_main.cpp`, `port_main.cpp`, `ex_gy91.cpp`를 `Arduino.h`/`Wire.h` 스텁과 함께 `-Wall -Wextra` 경고 없이 컴파일하고, 6장에 적은 pif 소스 24개와 미해결 심볼 없이 링크했다. `USE_I2C_WIRE`를 끈 쪽(`i2c.c` 경로)도 따로 컴파일해 돌렸다.
- 그 스텁을 pif 시험의 **GY-91 에뮬레이터**(`pif/test/sensor/gy91_emu.h`, 보조 버스와 AK8963까지 흉내 낸다)와 직접 만든 BMP280 레지스터 모형에 물려 예제를 그대로 돌렸다. 5장의 로그가 그 결과다. **WHO_AM_I를 0x71, 0x73, 0x70으로 바꿔 가며 세 번 돌려**, 9250과 9255에서는 지자기가 슬레이브 0을 타고 올라오고 6500에서는 지자기 설정이 통째로 생략되며 `Mag: none`이 뜨는 것을 확인했다.
- 실패하는 길도 네 가지 돌렸다: MPU 무응답, 계열이 아닌 WHO_AM_I, BMP280 자리의 BME280(0x60), 기압계 무응답. 네 경우 모두 `_fail()` 덕분에 진단 줄이 끝까지 나오는 것을 확인했다.
- BMP280 모형은 Bosch 데이터시트 예제의 보정값과 원시값을 넣은 것이라, 나오는 25.07 DegC / 1006.53 hPa는 **보상 계산이 맞다는 것까지만** 보여 준다.

에뮬레이터는 레지스터의 동작을 흉내 낼 뿐이다. 실제 측정값, 축의 방향, 지자기의 보정은 보드를 보고 맞출 것.
