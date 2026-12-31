#include "app_port.h"

#include "sensor/imu/pif_gy91_i2c.h"
#include "sensor/imu/pif_imu_sensor.h"
// The address of the AK8963 on the auxiliary bus, which the board's own header does not need.
#include "sensor/mag/pif_ak8963_i2c.h"

#include <math.h>


#define SEA_LEVEL		1031

// The GY-91 ties the address pin of both chips to the one header pin marked SDO: low gives 68h and 76h,
// high gives 69h and 77h. They move together on this board, but each chip is named here so that a board
// that wires them apart needs no more than the two numbers.
#define IMU_ADDR		MPU6500_I2C_ADDR(0)
#define BARO_ADDR		BMP280_I2C_ADDR(0)


PifI2cPort g_i2c_port;
PifLed g_led_l;
PifTimerManager g_timer_1ms;

static PifGy91 s_gy91;
static PifImuSensor s_imu_sensor;


static double getAltitude(double pressure, double seaLevelPressure)
{
    return (44330.0f * (1.0f - pow((double)pressure / (double)seaLevelPressure, 0.1902949f)));
}

// The board is sold with one of three chips on it, and only an MPU-9250 or an MPU-9255 has a magnetometer.
static const char* _imuName(uint8_t who_am_i)
{
	switch (who_am_i) {
	case GY91_IMU_MPU6500:	return "MPU-6500";
	case GY91_IMU_MPU9250:	return "MPU-9250";
	case GY91_IMU_MPU9255:	return "MPU-9255";
	default:				return "unknown";
	}
}

/**
 * @fn _probe
 * @brief Asks the two chips on the bus of the host what they are, before anything is set up: the WHO_AM_I
 *        of the MPU and the ID register of the BMP280, each through a temporary device.
 *
 *        pifGy91I2c_Init() reads the WHO_AM_I itself and would refuse a board it does not know, so this is
 *        not what makes the example work. It is here to tell the three reasons a board goes quiet apart --
 *        nothing on the bus, an address that is not the one the jumper says, and a chip the driver does not
 *        drive -- which one line of "init failed" cannot.
 * @return TRUE when the MPU answered with one of the three chips.
 */
static BOOL _probe()
{
	PifI2cDevice *p_device;
	uint8_t who_am_i = 0, id = 0;

	p_device = pifI2cPort_TemporaryDevice(&g_i2c_port, IMU_ADDR, NULL);
	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, MPU6500_REG_WHO_AM_I, &who_am_i)) {
		pifLog_Printf(LT_ERROR, "IMU: nothing answers at %Xh. Check the wiring, and AD0.",
				IMU_ADDR);
		return FALSE;
	}
	pifLog_Printf(LT_INFO, "IMU  @%Xh: WHO_AM_I=%Xh -> %s", IMU_ADDR, who_am_i,
			_imuName(who_am_i));
	if (!pifGy91_IsImu(who_am_i)) {
		pifLog_Print(LT_ERROR, "IMU: not a chip of the MPU-6500 family. Expected 70h, 71h or 73h.");
		return FALSE;
	}

	p_device = pifI2cPort_TemporaryDevice(&g_i2c_port, BARO_ADDR, NULL);
	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, BMP280_REG_ID, &id)) {
		pifLog_Printf(LT_WARN, "Baro @%Xh: no answer. Check SDO.", BARO_ADDR);
	}
	else if (id != BMP280_WHO_AM_I_CONST) {
		// 0x60 is a BME280, which has a humidity sensor the BMP280 driver knows nothing of.
		pifLog_Printf(LT_WARN, "Baro @%Xh: ID=%Xh, not the %Xh of a BMP280%s", BARO_ADDR, id,
				BMP280_WHO_AM_I_CONST, id == 0x60 ? " (a BME280 reads 60h)" : "");
	}
	else {
		pifLog_Printf(LT_INFO, "Baro @%Xh: ID=%Xh -> BMP280", BARO_ADDR, id);
	}
	return TRUE;
}

/**
 * @fn _printIdent
 * @brief Says what the board turned out to hold once it is up: the chip the MPU reported, and, when it has
 *        a magnetometer, the AK8963 behind it -- read over the auxiliary bus, which is proof that the way
 *        through the MPU to it is open.
 */
static void _printIdent()
{
	uint8_t wia = 0;

	pifLog_Printf(LT_INFO, "GY-91: %s, %s magnetometer", _imuName(s_gy91._who_am_i),
			pifGy91_HasMag(&s_gy91) ? "with a" : "no");

	if (!pifGy91_HasMag(&s_gy91)) {
		pifLog_Print(LT_INFO, "Mag: none. An MPU-6500 has no AK8963 in the package.");
		return;
	}

	// Slave 4 of the auxiliary master does one register at a time, which is what a PifMpu6500Aux device is.
	if (pifDeviceReg_ReadRegByte(&s_gy91._aux.parent, AK8963_REG_WIA, &wia)) {
		pifLog_Printf(LT_INFO, "Mag  @%Xh on the aux bus: WIA=%Xh -> %s", AK8963_I2C_ADDR(0), wia,
				wia == 0x48 ? "AK8963" : "unknown");
	}
	else {
		pifLog_Print(LT_WARN, "Mag: the aux bus would not answer.");
	}
}

/**
 * @fn _fail
 * @brief Gets the diagnosis above off the board on the way out. appSetup() returning FALSE takes pif_Init()
 *        to pif_Exit(), which drops every task, the transmit task of the UART among them -- so a log line
 *        written on a failing path would sit in the buffer and never leave. This hands the buffer to the
 *        UART and waits for it.
 * @return FALSE, so that a caller can return it straight.
 */
static BOOL _fail()
{
	pifLog_SendAndExit();
	return FALSE;
}

static uint32_t _taskGy91(PifTask *p_task)
{
	static uint8_t step = 0;
	float gyro[3], accel[3], mag[3];
	int16_t temperature;

	(void)p_task;

	switch (step) {
	case 0:
		pifLog_Printf(LT_NONE, "\n\n\tX\t\tY\t\tZ");
		if (pifImuSensor_ReadRawGyro(&s_imu_sensor, gyro)) {
			pifLog_Printf(LT_NONE, "\nGyroR:\t%f\t%f\t%f", gyro[0], gyro[1], gyro[2]);
		}
		else {
			pifLog_Printf(LT_NONE, "\nGyroR:\tError");
		}
		step++;
		break;

	case 1:
		if (pifImuSensor_ReadGyro(&s_imu_sensor, gyro)) {
			pifLog_Printf(LT_NONE, "\nGyroN:\t%f\t%f\t%f", gyro[0], gyro[1], gyro[2]);
		}
		else {
			pifLog_Printf(LT_NONE, "\nGyroN:\tError");
		}
		step++;
		break;

	case 2:
		if (pifImuSensor_ReadRawAccel(&s_imu_sensor, accel)) {
			pifLog_Printf(LT_NONE, "\nAccelR:\t%f\t%f\t%f", accel[0], accel[1], accel[2]);
		}
		else {
			pifLog_Printf(LT_NONE, "\nAccelR:\tError");
		}
		step++;
		break;

	case 3:
		if (pifImuSensor_ReadAccel(&s_imu_sensor, accel)) {
			pifLog_Printf(LT_NONE, "\nAccelN:\t%f\t%f\t%f", accel[0], accel[1], accel[2]);
		}
		else {
			pifLog_Printf(LT_NONE, "\nAccelN:\tError");
		}
		step++;
		break;

	case 4:
		// On an MPU-6500 there is nothing to read, and saying so beats a line of errors every half second.
		if (!pifGy91_HasMag(&s_gy91)) {
			pifLog_Printf(LT_NONE, "\nMag:\tnone (%s)", _imuName(s_gy91._who_am_i));
			step = 6;
			break;
		}
		if (pifImuSensor_ReadRawMag(&s_imu_sensor, mag)) {
			pifLog_Printf(LT_NONE, "\nMagR:\t%f\t%f\t%f", mag[0], mag[1], mag[2]);
		}
		else {
			// The magnetometer measures at its own rate, so a sample the MPU has not refreshed yet is
			// not an error.
			pifLog_Printf(LT_NONE, "\nMagR:\tNo new sample");
		}
		step++;
		break;

	case 5:
		if (pifImuSensor_ReadMag(&s_imu_sensor, mag)) {
			pifLog_Printf(LT_NONE, "\nMagN:\t%f\t%f\t%f", mag[0], mag[1], mag[2]);
		}
		else {
			pifLog_Printf(LT_NONE, "\nMagN:\tNo new sample");
		}
		step++;
		break;

	case 6:
		if (pifMpu6500_ReadTemperature(&s_gy91._mpu, &temperature)) {
			// temp_scale is 100, so the reading is hundredths of a degree.
			pifLog_Printf(LT_NONE, "\nIMU Temp : %2f DegC", temperature / 100.0f);
		}
		else {
			pifLog_Printf(LT_NONE, "\nIMU Temp : Error");
		}
		step = 0;
		break;
	}
	return 0;
}

static void _evtBaroRead(float pressure, float temperature)
{
	pifLog_Printf(LT_NONE, "\nBaro Temp : %2f DegC", temperature);
	pifLog_Printf(LT_NONE, "\nBaro : %2f hPa, %f m", pressure, getAltitude(pressure, SEA_LEVEL));
}

BOOL appSetup()
{
	PifGy91Param param;

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***              ex_gy91             ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");

	if (!_probe()) return _fail();

    pifImuSensor_Init(&s_imu_sensor);

    memset(&param, 0, sizeof(PifGy91Param));
    // GY91_IMU_AUTO: the chip says what it is, and the driver leaves the magnetometer out of an MPU-6500.
    // Name the chip here instead when a clone answers with a WHO_AM_I of its own.
    param.imu = GY91_IMU_AUTO;
    param.mpu6500_smplrt_div = 9;																		// 1kHz / (1 + 9) = 100Hz
    param.mpu6500_dlpf_cfg = MPU6500_DLPF_CFG_41HZ;
    param.mpu6500_gyro_fs_sel = MPU6500_GYRO_FS_SEL_2000DPS;
    param.mpu6500_accel_fs_sel = MPU6500_ACCEL_FS_SEL_8G;
    param.mpu6500_i2c_mst_clk = MPU6500_I2C_MST_CLK_400KHZ;
    param.ak8963_mode = AK8963_MODE_CONTINUOUS_2;														// 100Hz
    param.ak8963_output_bit = AK8963_BIT_16;
    param.bmp280_osrs_p = BMP280_OSRS_P_X16;
    param.bmp280_osrs_t = BMP280_OSRS_T_X2;
    param.bmp280_read_period = 2000;																	// 2000ms
    param.bmp280_evt_read = _evtBaroRead;
    if (!pifGy91I2c_Init(&s_gy91, PIF_ID_AUTO, &g_i2c_port, IMU_ADDR, BARO_ADDR, NULL,
    		&param, &s_imu_sensor)) {
    	pifLog_Printf(LT_ERROR, "GY-91 init failed, error %d", pif_error);
    	return _fail();
    }
#ifdef USE_I2C_WIRE
    s_gy91._mpu._p_device->max_transfer_size = 32;
    s_gy91._bmp280._p_device->max_transfer_size = 32;
#endif
    s_gy91._mpu.temp_scale = 100;
    pifTask_Resume(s_gy91._bmp280._p_task);

    _printIdent();

    if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 500000, _taskGy91, NULL, TRUE)) return _fail();		// 500ms

    if (!pifLed_AttachSBlink(&g_led_l, 500)) return _fail();											// 500ms
    g_led_l._p_task->name = "LedL";
    pifLed_SBlinkOn(&g_led_l, 1 << 0);

	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
    return TRUE;
}
