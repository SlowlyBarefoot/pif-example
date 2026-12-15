#include "app_port.h"


/// The datasheet asks for 1 s at the least between two measurements, and 2 s is the sampling
/// period it calls typical. Below that the checksum starts failing.
#define DHT11_PERIOD_MS			2000

// The DHT11 is specified for 0~50 degrees and 20~90 %RH. A frame whose checksum adds up can
// still carry nonsense, so a reading outside a margin around that range is dropped as noise.
#define DHT11_RH_MAX			100
#define DHT11_TEMP_X10_MIN		(-200)
#define DHT11_TEMP_X10_MAX		800


typedef enum EnDht11Step
{
	DHT11_STEP_START = 0,	///< Pull the line LOW and leave it there
	DHT11_STEP_READ			///< Let it go and take the 40 bits
} Dht11Step;


static uint32_t s_ok_count = 0;
static uint32_t s_ng_count = 0;


/**
 * @brief One measurement in two releases of the same task.
 *
 * The start pulse must be LOW for 18 ms, which is far too long to sit and wait in a
 * cooperative scheduler. So the task pulls the line down, returns DHT11_START_LOW_MS as the
 * period of the next release only, and reads the bits when it comes back. Returning 0 after
 * that puts the default period back, so one measurement every DHT11_PERIOD_MS.
 */
static uint32_t _taskDht11(PifTask* p_task)
{
	static Dht11Step s_step = DHT11_STEP_START;
	uint8_t data[DHT11_DATA_SIZE];
	int16_t temp_x10;
	uint16_t abs_x10;

	(void)p_task;

	switch (s_step) {
	case DHT11_STEP_START:
		portDht11Start();
		s_step = DHT11_STEP_READ;
		return DHT11_START_LOW_MS * 1000UL;

	case DHT11_STEP_READ:
	default:
		s_step = DHT11_STEP_START;

		// No retry here. The sensor would refuse another start pulse this soon anyway, and
		// the next period is only two seconds away.
		if (!portDht11Read(data)) {
			s_ng_count++;
			pifLog_Printf(LT_WARN, "DHT11: no frame (OK=%lu NG=%lu)",
					(unsigned long)s_ok_count, (unsigned long)s_ng_count);
			break;
		}

		// A DHT11 mostly sends 0 for both decimal bytes. Some units put tenths in the low
		// nibble of the temperature decimal and mark a negative value with its top bit.
		temp_x10 = (int16_t)data[2] * 10 + (data[3] & 0x7F);
		if (data[3] & 0x80) temp_x10 = -temp_x10;

		if (data[0] > DHT11_RH_MAX ||
				temp_x10 < DHT11_TEMP_X10_MIN || temp_x10 > DHT11_TEMP_X10_MAX) {
			s_ng_count++;
			pifLog_Printf(LT_WARN, "DHT11: out of range  raw=%02X %02X %02X %02X %02X",
					data[0], data[1], data[2], data[3], data[4]);
			break;
		}

		s_ok_count++;
		abs_x10 = temp_x10 < 0 ? -temp_x10 : temp_x10;
		pifLog_Printf(LT_INFO, "Temp=%s%u.%uC Humi=%u%%  raw=%02X %02X %02X %02X %02X",
				temp_x10 < 0 ? "-" : "", abs_x10 / 10, abs_x10 % 10, data[0],
				data[0], data[1], data[2], data[3], data[4]);
		break;
	}
	return 0;
}

BOOL appSetup()
{
	PifTask* p_task;

	// TM_PERIOD runs the first time one period from here, so the first reading comes at 2 s.
	// That suits the sensor: a DHT11 answers unreliably for about a second after power up.
	p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, DHT11_PERIOD_MS * 1000UL, _taskDht11, NULL, TRUE);
	if (!p_task) return FALSE;
	p_task->name = "DHT11";

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***             ex_dht11             ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Period=%ums Task=%d/%d\n", DHT11_PERIOD_MS, pifTaskManager_Count(), TASK_SIZE);
	return TRUE;
}
