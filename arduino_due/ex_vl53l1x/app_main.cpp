#include "app_port.h"

#include <stdlib.h>


// Up to about 4m, against VL53L1X_DISTANCE_MODE_SHORT, which reaches 1.3m and is the better of the
// two under bright light. The short mode is also the only one that offers a 15ms budget.
#define TOF_DISTANCE_MODE		VL53L1X_DISTANCE_MODE_LONG

// How long one measurement takes. A longer budget reaches further and is less noisy; a shorter one
// gives more measurements a second. One of 15, 20, 33, 50, 100, 200, 500; 15 only in the short mode.
#define TOF_TIMING_BUDGET_MS	50

// How far apart the starts of the measurements are, which has to be the budget or more. A few ms of
// room on top is what the datasheet asks for. 0 hands the pacing to the device, which then starts
// each measurement as soon as the one before it is over.
#define TOF_PERIOD_MS			55

// The reading task polls this often. Five times inside a measurement, so a measurement is never
// left sitting for long even when GPIO1 is not wired.
#define TOF_READ_MS				10

#define REPORT_US				1000000

// How many good measurements a calibration averages, and how many it is allowed to look at to find
// them. The second number is what gets a run with nothing in front of the sensor to give up instead
// of waiting for a target that is never coming.
#define TOF_CAL_SAMPLES			50
#define TOF_CAL_ATTEMPTS		100

// The command line, in 48 bytes. The longest of the commands below is "window out 100 500", which
// is well inside it.
#define CMD_BUFFER_SIZE			48


// What a calibration under way is working on.
enum {
	CAL_NONE = 0,
	CAL_OFFSET,
	CAL_XTALK
};


PifI2cPort g_i2c_port;
PifLed g_led_l;
PifVl53l1x g_vl53l1x;

static uint16_t s_count;					// Measurements since the last report
static uint16_t s_errors;					// Reads that failed since then
static uint8_t s_status = 0xFE;				// Status of the measurement before this one, for the change
static PifVl53l1xResult s_last;

// The device has no way to read these back, so what the commands put in is kept here to report. 0
// means this example has not set it and the device is on the default of its configuration block.
static uint16_t s_signal_threshold;			// kcps per SPAD
static uint16_t s_sigma_threshold;			// mm
static uint16_t s_window_low;				// mm
static uint16_t s_window_high;				// mm

// A calibration rides the measurements of the reading task, so nothing here blocks. It runs the device
// itself: stopped before it zeroes the term it is calibrating, ranging while it averages, and stopped
// again once it is over.
static uint8_t s_cal;						// CAL_NONE unless one is under way
static uint16_t s_cal_target;				// Where the target really is, in mm
static uint8_t s_cal_valid;					// Good measurements in the averages
static uint16_t s_cal_tries;				// Measurements looked at, good or not
static uint32_t s_cal_distance;
static uint32_t s_cal_signal;
static uint32_t s_cal_spad;


// The statuses this example is likely to meet. Anything else is a condition the device puts no name
// on, and its number is printed as it is.
static const char *_statusText(uint8_t status)
{
	switch (status) {
	case VL53L1X_RANGE_STATUS_VALID:			return "ok";
	case VL53L1X_RANGE_STATUS_SIGMA_FAIL:		return "sigma";
	case VL53L1X_RANGE_STATUS_SIGNAL_FAIL:		return "signal";
	case VL53L1X_RANGE_STATUS_MIN_RANGE_FAIL:	return "too near";
	case VL53L1X_RANGE_STATUS_OUT_OF_BOUNDS:	return "out of bounds";
	case VL53L1X_RANGE_STATUS_HARDWARE_FAIL:	return "hardware";
	case VL53L1X_RANGE_STATUS_WRAPAROUND:		return "wraparound";
	case VL53L1X_RANGE_STATUS_NONE:				return "none";
	default:									return "?";
	}
}

static const char *_modeText(PifVl53l1xDistanceMode mode)
{
	return mode == VL53L1X_DISTANCE_MODE_SHORT ? "short" : "long";
}

static const char *_windowText(PifVl53l1xWindow window)
{
	switch (window) {
	case VL53L1X_WINDOW_BELOW_LOW:		return "below";
	case VL53L1X_WINDOW_ABOVE_HIGH:		return "above";
	case VL53L1X_WINDOW_OUT_OF_WINDOW:	return "out";
	case VL53L1X_WINDOW_IN_WINDOW:		return "in";
	default:							return "off";
	}
}

// atoi() cannot tell a number from a word: it reads both "0" and "fast" as 0. That matters here,
// where 0 is a setting of its own.
static BOOL _number(const char *p_text, long *p_value)
{
	char *p_end;

	*p_value = strtol(p_text, &p_end, 10);
	return p_end != p_text && !*p_end;
}

// The device, or the driver ahead of it, refused. pif_error says which: E_INVALID_PARAM for a
// setting the device has no room for, E_TRANSFER_FAILED for a bus that did not answer. The line
// says as much as the command line would, so the command itself is left on no error.
static int _failed(const char *p_what)
{
	pifLog_Printf(LT_NONE, "  %s refused, error %u\n", p_what, (unsigned)pif_error);
	return PIF_LOG_CMD_NO_ERROR;
}


// ----- Calibration -----------------------------------------------------------------------------

// Ends a run, however it ended, and leaves the device as a run leaves it: stopped.
static void _calEnd(void)
{
	s_cal = CAL_NONE;
	if (!g_vl53l1x._ranging) return;

	if (!pifVl53l1x_StopRanging(&g_vl53l1x)) {
		pifLog_Printf(LT_ERROR, "Cal: the device would not stop, error %u", (unsigned)pif_error);
		return;
	}
	// Said out loud: the run turned the measurements on, so it says when it turns them off again.
	pifLog_Print(LT_INFO, "Cal: Ranging=off");
}

// Takes the term being calibrated out of the way, so that what the measurements show is the whole
// error, then runs the device and leaves the averaging to _calFeed() as the measurements arrive.
static int _calStart(uint8_t kind, uint16_t target)
{
	// A measurement that was already under way when the zeroing went out would still carry the old
	// setting, so the device is stopped first rather than that measurement let past.
	if (g_vl53l1x._ranging) {
		if (!pifVl53l1x_StopRanging(&g_vl53l1x)) return _failed("stop");
	}

	if (kind == CAL_OFFSET) {
		if (!pifVl53l1x_SetOffset(&g_vl53l1x, 0)) return _failed("offset");
	}
	else {
		if (!pifVl53l1x_SetXtalk(&g_vl53l1x, 0)) return _failed("xtalk");
	}

	s_cal_target = target;
	s_cal_valid = 0;
	s_cal_tries = 0;
	s_cal_distance = 0;
	s_cal_signal = 0;
	s_cal_spad = 0;
	s_cal = kind;

	if (!pifVl53l1x_StartRanging(&g_vl53l1x)) {
		s_cal = CAL_NONE;
		return _failed("start");
	}

	pifLog_Printf(LT_INFO, "Cal: %s against a target at %umm, %u measurements",
			kind == CAL_OFFSET ? "offset" : "xtalk", (unsigned)target, (unsigned)TOF_CAL_SAMPLES);
	return PIF_LOG_CMD_NO_ERROR;
}

// One measurement into the averages, and the answer once there are enough of them.
static void _calFeed(const PifVl53l1xResult *p_result)
{
	uint32_t distance, signal, spad, xtalk;
	int16_t offset;

	s_cal_tries++;
	if (p_result->range_status == VL53L1X_RANGE_STATUS_VALID) {
		s_cal_distance += p_result->distance;
		s_cal_signal += p_result->signal_rate;
		s_cal_spad += p_result->spad_count;
		s_cal_valid++;
	}

	if (s_cal_valid < TOF_CAL_SAMPLES) {
		if (s_cal_tries < TOF_CAL_ATTEMPTS) return;
		pifLog_Printf(LT_WARN, "Cal: gave up after %u measurements, only %u of them good",
				(unsigned)s_cal_tries, (unsigned)s_cal_valid);
		_calEnd();
		return;
	}

	distance = s_cal_distance / s_cal_valid;

	if (s_cal == CAL_OFFSET) {
		// Whatever the device reads short or long of where the target really is, taken out from here on.
		offset = (int16_t)((int32_t)s_cal_target - (int32_t)distance);
		if (!pifVl53l1x_SetOffset(&g_vl53l1x, offset)) {
			pifLog_Printf(LT_ERROR, "Cal: the offset would not go in, error %u", (unsigned)pif_error);
		}
		else {
			pifLog_Printf(LT_INFO, "Cal: target %umm, measured %umm, offset %dmm",
					(unsigned)s_cal_target, (unsigned)distance, (int)offset);
		}
	}
	else {
		signal = s_cal_signal / s_cal_valid;
		spad = s_cal_spad / s_cal_valid;

		// The crosstalk is the light the cover glass sends straight back, which pulls the reading in.
		// A device that already reads the target where it is has none to take out, and a reading that
		// is long is some other problem.
		if (distance >= s_cal_target || !spad) {
			pifLog_Printf(LT_WARN, "Cal: measured %umm against a target at %umm, so there is no crosstalk to take out",
					(unsigned)distance, (unsigned)s_cal_target);
		}
		else {
			// ST's formula, in whole numbers and in an order that keeps every step inside 32 bits:
			//   crosstalk = 1000 * signal / SPADs * (target - measured) / target
			xtalk = signal * (s_cal_target - distance) / s_cal_target;
			xtalk = xtalk * 1000 / spad;
			if (xtalk > 0xFFFF) xtalk = 0xFFFF;

			if (!pifVl53l1x_SetXtalk(&g_vl53l1x, (uint16_t)xtalk)) {
				pifLog_Printf(LT_ERROR, "Cal: the crosstalk would not go in, error %u", (unsigned)pif_error);
			}
			else {
				pifLog_Printf(LT_INFO, "Cal: target %umm, measured %umm, Sig:%u/%u, xtalk %ucps",
						(unsigned)s_cal_target, (unsigned)distance, (unsigned)signal, (unsigned)spad,
						(unsigned)xtalk);
			}
		}
	}

	_calEnd();
}


// ----- Commands --------------------------------------------------------------------------------

// tof
//   with nothing after it, what the device is set to and the measurement read last
//   start | stop            ranging on and off
//   mode short | long       1.3m under bright light, or 4m
//   budget <ms>             15, 20, 33, 50, 100, 200 or 500; 15 only in the short mode
//   period <ms>             how far apart the measurements start, the budget or more, or 0
static int _cmdTof(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifVl53l1x *p_tof = (PifVl53l1x *)p_entry->p_context;
	PifVl53l1xDistanceMode mode;
	long value;

	if (argc == 0) {
		pifLog_Printf(LT_NONE, "  Mode=%s Budget=%ums Period=%ums Ranging=%s\n",
				_modeText(p_tof->_distance_mode), (unsigned)p_tof->_timing_budget,
				(unsigned)p_tof->_inter_measurement, p_tof->_ranging ? "on" : "off");
		pifLog_Printf(LT_NONE, "  D:%umm St:%u(%s) Sig:%u Amb:%u SPAD:%u\n",
				(unsigned)s_last.distance, (unsigned)s_last.range_status,
				_statusText(s_last.range_status), (unsigned)s_last.signal_rate,
				(unsigned)s_last.ambient_rate, (unsigned)s_last.spad_count);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "start")) {
		if (!pifVl53l1x_StartRanging(p_tof)) return _failed("start");
		pifLog_Print(LT_NONE, "  Ranging=on\n");
		return PIF_LOG_CMD_NO_ERROR;
	}
	if (!pif_StrCaseCmp(argv[0], "stop")) {
		// Nothing would feed a calibration once the measurements stop.
		s_cal = CAL_NONE;
		if (!pifVl53l1x_StopRanging(p_tof)) return _failed("stop");
		pifLog_Print(LT_NONE, "  Ranging=off\n");
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;

	if (!pif_StrCaseCmp(argv[0], "mode")) {
		if (!pif_StrCaseCmp(argv[1], "short")) mode = VL53L1X_DISTANCE_MODE_SHORT;
		else if (!pif_StrCaseCmp(argv[1], "long")) mode = VL53L1X_DISTANCE_MODE_LONG;
		else return PIF_LOG_CMD_INVALID_ARG;
		// The budget is written again underneath, since what it means depends on the mode.
		if (!pifVl53l1x_SetDistanceMode(p_tof, mode)) return _failed("mode");
	}
	else if (!pif_StrCaseCmp(argv[0], "budget")) {
		if (!_number(argv[1], &value) || value < 0 || value > 0xFFFF) return PIF_LOG_CMD_INVALID_ARG;
		// A budget the device has no setting for is refused, with pif_error on E_INVALID_PARAM.
		if (!pifVl53l1x_SetTimingBudget(p_tof, (uint16_t)value)) return _failed("budget");
	}
	else if (!pif_StrCaseCmp(argv[0], "period")) {
		if (!_number(argv[1], &value) || value < 0 || value > 60000) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifVl53l1x_SetInterMeasurementPeriod(p_tof, (uint32_t)value)) return _failed("period");
	}
	else return PIF_LOG_CMD_INVALID_ARG;

	pifLog_Printf(LT_NONE, "  Mode=%s Budget=%ums Period=%ums\n", _modeText(p_tof->_distance_mode),
			(unsigned)p_tof->_timing_budget, (unsigned)p_tof->_inter_measurement);
	return PIF_LOG_CMD_NO_ERROR;
}

// roi
//   with nothing after it, the region of interest now in use
//   <x> <y>                 4 to 16 SPADs each way, out of the 16x16 of the whole array
//   centre <spad>           which SPAD of the array the region is built around
static int _cmdRoi(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifVl53l1x *p_tof = (PifVl53l1x *)p_entry->p_context;
	long x, y;

	if (argc == 0) {
		pifLog_Printf(LT_NONE, "  Roi=%ux%u SPADs\n", (unsigned)p_tof->_roi_x, (unsigned)p_tof->_roi_y);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "centre") || !pif_StrCaseCmp(argv[0], "center")) {
		if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
		if (!_number(argv[1], &x) || x < 0 || x > 255) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifVl53l1x_SetRoiCenter(p_tof, (uint8_t)x)) return _failed("centre");
		pifLog_Printf(LT_NONE, "  Centre=%u\n", (unsigned)x);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_number(argv[0], &x) || x < 0 || x > 255) return PIF_LOG_CMD_INVALID_ARG;
	if (!_number(argv[1], &y) || y < 0 || y > 255) return PIF_LOG_CMD_INVALID_ARG;
	// 4 to 16 each way, which the driver is what checks.
	if (!pifVl53l1x_SetRoi(p_tof, (uint8_t)x, (uint8_t)y)) return _failed("roi");

	pifLog_Printf(LT_NONE, "  Roi=%ux%u SPADs\n", (unsigned)p_tof->_roi_x, (unsigned)p_tof->_roi_y);
	return PIF_LOG_CMD_NO_ERROR;
}

// window
//   with nothing after it, which measurements the device is reporting
//   off                     every measurement, which is how the device starts
//   below | above <low> <high>
//   out | in <low> <high>   only the measurements on that side of the pair, in mm
//
// The ones the device holds back never reach the reading task, so N in the report line falls to
// however many got through.
static int _cmdWindow(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifVl53l1x *p_tof = (PifVl53l1x *)p_entry->p_context;
	PifVl53l1xWindow window;
	long low = 0, high = 0;

	if (argc == 0) {
		pifLog_Printf(LT_NONE, "  Window=%s Low=%umm High=%umm\n", _windowText(p_tof->_window),
				(unsigned)s_window_low, (unsigned)s_window_high);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "off")) window = VL53L1X_WINDOW_EVERY_SAMPLE;
	else if (!pif_StrCaseCmp(argv[0], "below")) window = VL53L1X_WINDOW_BELOW_LOW;
	else if (!pif_StrCaseCmp(argv[0], "above")) window = VL53L1X_WINDOW_ABOVE_HIGH;
	else if (!pif_StrCaseCmp(argv[0], "out")) window = VL53L1X_WINDOW_OUT_OF_WINDOW;
	else if (!pif_StrCaseCmp(argv[0], "in")) window = VL53L1X_WINDOW_IN_WINDOW;
	else return PIF_LOG_CMD_INVALID_ARG;

	if (window != VL53L1X_WINDOW_EVERY_SAMPLE) {
		if (argc < 3) return PIF_LOG_CMD_TOO_FEW_ARGS;
		if (!_number(argv[1], &low) || low < 0 || low > 0xFFFF) return PIF_LOG_CMD_INVALID_ARG;
		if (!_number(argv[2], &high) || high < 0 || high > 0xFFFF) return PIF_LOG_CMD_INVALID_ARG;
	}

	if (!pifVl53l1x_SetDistanceThreshold(p_tof, window, (uint16_t)low, (uint16_t)high))
		return _failed("window");
	s_window_low = (uint16_t)low;
	s_window_high = (uint16_t)high;

	pifLog_Printf(LT_NONE, "  Window=%s Low=%umm High=%umm\n", _windowText(p_tof->_window),
			(unsigned)s_window_low, (unsigned)s_window_high);
	return PIF_LOG_CMD_NO_ERROR;
}

// filter
//   with nothing after it, what this example last set
//   signal <kcps>           a measurement whose return signal is under this is given status 2
//   sigma <mm>              one whose spread is over this is given status 1
static int _cmdFilter(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifVl53l1x *p_tof = (PifVl53l1x *)p_entry->p_context;
	long value;

	if (argc == 0) {
		pifLog_Printf(LT_NONE, "  Signal=%ukcps Sigma=%umm (0 = left at what the device starts with)\n",
				(unsigned)s_signal_threshold, (unsigned)s_sigma_threshold);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_number(argv[1], &value) || value < 0 || value > 0xFFFF) return PIF_LOG_CMD_INVALID_ARG;

	if (!pif_StrCaseCmp(argv[0], "signal")) {
		if (!pifVl53l1x_SetSignalThreshold(p_tof, (uint16_t)value)) return _failed("signal");
		s_signal_threshold = (uint16_t)value;
	}
	else if (!pif_StrCaseCmp(argv[0], "sigma")) {
		if (!pifVl53l1x_SetSigmaThreshold(p_tof, (uint16_t)value)) return _failed("sigma");
		s_sigma_threshold = (uint16_t)value;
	}
	else return PIF_LOG_CMD_INVALID_ARG;

	pifLog_Printf(LT_NONE, "  Signal=%ukcps Sigma=%umm\n", (unsigned)s_signal_threshold,
			(unsigned)s_sigma_threshold);
	return PIF_LOG_CMD_NO_ERROR;
}

// cal
//   with nothing after it, the offset and crosstalk the device is holding
//   offset <mm>             put a target at <mm> and let it work out the offset
//   xtalk <mm>              the same for the crosstalk of the cover glass
//   set offset <mm>         write a figure straight in, without measuring
//   set xtalk <cps>
//   stop                    drop a run under way
//
// Both runs drive the device themselves: ranging off while the term being calibrated is zeroed, on
// for the TOF_CAL_SAMPLES good measurements they average, and off again once they are over. So they
// can be asked for from a standing start, and what they leave behind is a stopped device. Neither
// returns anything until it has its measurements, so the answer comes as a log line a second or two
// later, not as the reply to the command.
static int _cmdCal(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifVl53l1x *p_tof = (PifVl53l1x *)p_entry->p_context;
	uint16_t xtalk;
	int16_t offset;
	long value;

	if (argc == 0) {
		if (!pifVl53l1x_GetOffset(p_tof, &offset)) return _failed("read");
		if (!pifVl53l1x_GetXtalk(p_tof, &xtalk)) return _failed("read");
		pifLog_Printf(LT_NONE, "  Offset=%dmm Xtalk=%ucps Running=%s\n", (int)offset, (unsigned)xtalk,
				s_cal == CAL_NONE ? "no" : (s_cal == CAL_OFFSET ? "offset" : "xtalk"));
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "stop")) {
		// Only a run of its own is stopped here. Ranging the command line turned on is left alone.
		if (s_cal == CAL_NONE) {
			pifLog_Print(LT_NONE, "  Nothing to drop.\n");
		}
		else {
			_calEnd();
			pifLog_Print(LT_NONE, "  Dropped, Ranging=off\n");
		}
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "set")) {
		if (argc < 3) return PIF_LOG_CMD_TOO_FEW_ARGS;
		if (!_number(argv[2], &value)) return PIF_LOG_CMD_INVALID_ARG;

		if (!pif_StrCaseCmp(argv[1], "offset")) {
			// The register holds quarters of a mm in sixteen bits.
			if (value < -1023 || value > 1023) return PIF_LOG_CMD_INVALID_ARG;
			if (!pifVl53l1x_SetOffset(p_tof, (int16_t)value)) return _failed("offset");
		}
		else if (!pif_StrCaseCmp(argv[1], "xtalk")) {
			if (value < 0 || value > 0xFFFF) return PIF_LOG_CMD_INVALID_ARG;
			if (!pifVl53l1x_SetXtalk(p_tof, (uint16_t)value)) return _failed("xtalk");
		}
		else return PIF_LOG_CMD_INVALID_ARG;

		// Read back rather than echoed: both registers are fixed point, so what the device holds is
		// the figure rounded to what it can hold.
		if (!pifVl53l1x_GetOffset(p_tof, &offset)) return _failed("read");
		if (!pifVl53l1x_GetXtalk(p_tof, &xtalk)) return _failed("read");
		pifLog_Printf(LT_NONE, "  Offset=%dmm Xtalk=%ucps\n", (int)offset, (unsigned)xtalk);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
	// Nearer than 10mm is inside the device, and further than 4000mm is past what it reaches.
	if (!_number(argv[1], &value) || value < 10 || value > 4000) return PIF_LOG_CMD_INVALID_ARG;

	if (!pif_StrCaseCmp(argv[0], "offset")) return _calStart(CAL_OFFSET, (uint16_t)value);
	if (!pif_StrCaseCmp(argv[0], "xtalk")) return _calStart(CAL_XTALK, (uint16_t)value);
	return PIF_LOG_CMD_INVALID_ARG;
}

const PifLogCmdEntry c_cmd_table[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", NULL },
	{ "tof", _cmdTof, "Sensor", "[start | stop | mode short|long | budget <ms> | period <ms>]", &g_vl53l1x },
	{ "roi", _cmdRoi, "Region of interest", "[<x> <y> | centre <spad>]", &g_vl53l1x },
	{ "window", _cmdWindow, "Report only some measurements", "[off | below|above|out|in <low> <high>]", &g_vl53l1x },
	{ "filter", _cmdFilter, "Reject weak measurements", "[signal <kcps> | sigma <mm>]", &g_vl53l1x },
	{ "cal", _cmdCal, "Calibrate", "[offset <mm> | xtalk <mm> | set offset|xtalk <n> | stop]", &g_vl53l1x },

	{ NULL, NULL, NULL, NULL }
};


// One of these per measurement, about 18 a second with the settings above. The line is only written
// when the status changes, since 18 lines a second would fill the log and say nothing new; the
// report task below prints the distance itself.
static void _evtVl53l1xRead(PifVl53l1x *p_owner, BOOL result, const PifVl53l1xResult *p_result)
{
	(void)p_owner;

	if (!result) {
		// A transfer failed. p_result still carries the measurement before it, so it is not printed.
		s_errors++;
		return;
	}

	s_count++;
	s_last = *p_result;

	// A calibration is nothing but these same measurements, counted and averaged.
	if (s_cal != CAL_NONE) _calFeed(p_result);

	if (p_result->range_status != s_status) {
		s_status = p_result->range_status;
		pifLog_Printf(LT_INFO, "Status: %u(%s) D:%umm", (unsigned)p_result->range_status,
				_statusText(p_result->range_status), (unsigned)p_result->distance);
	}
}

// Once a second.
//   D     distance to the target in mm, which only a status of 0 makes good
//   St    the status of that measurement
//   Sig   the return signal of the target, in kcps per SPAD
//   Amb   the ambient light the measurement had to work against, in the same unit
//   SPAD  how many SPADs the device used, which it picks to suit the signal
//   N     measurements in the last second, and the reads that failed
static uint32_t _taskReport(PifTask *p_task)
{
	(void)p_task;

	// Nothing to report while the device is stopped: every figure here is of the measurement read last,
	// so the line would go on saying the same thing and read as if the device were still measuring.
	if (!g_vl53l1x._ranging) return 0;

	pifLog_Printf(LT_INFO, "Range: D:%umm St:%u(%s) Sig:%u Amb:%u SPAD:%u N:%u/%u",
			(unsigned)s_last.distance, (unsigned)s_last.range_status, _statusText(s_last.range_status),
			(unsigned)s_last.signal_rate, (unsigned)s_last.ambient_rate, (unsigned)s_last.spad_count,
			(unsigned)s_count, (unsigned)s_errors);
	s_count = 0;
	s_errors = 0;
	return 0;
}

BOOL appSetup()
{
	// Waits for the firmware, checks the model ID, writes the configuration the device needs before
	// it can range at all, and takes the one measurement that calibrates the part. It holds the CPU
	// for about 100ms doing it, which is why it is here and not in a task.
	if (!pifVl53l1x_Init(&g_vl53l1x, PIF_ID_AUTO, &g_i2c_port, VL53L1X_I2C_ADDR, NULL)) return FALSE;
#ifdef USE_I2C_WIRE
	// The Wire buffer holds 32 bytes, and a write of this device carries two address bytes in front
	// of its data. Nothing here goes near that - the longest transfer is the 17 byte result read -
	// but the limit is set all the same, so that a longer one would be split rather than cut off.
	g_vl53l1x._p_device->max_transfer_size = 30;
#endif

	if (!pifVl53l1x_SetDistanceMode(&g_vl53l1x, TOF_DISTANCE_MODE)) return FALSE;
	if (!pifVl53l1x_SetTimingBudget(&g_vl53l1x, TOF_TIMING_BUDGET_MS)) return FALSE;
	if (!pifVl53l1x_SetInterMeasurementPeriod(&g_vl53l1x, TOF_PERIOD_MS)) return FALSE;

	if (!pifVl53l1x_AttachTaskForReading(&g_vl53l1x, PIF_ID_AUTO, TOF_READ_MS, _evtVl53l1xRead, TRUE, NULL))
		return FALSE;
	// After the task exists: the interrupt brings that task forward and has nothing to bring
	// forward before it.
	portVl53l1xAttachInterrupt();

	// From here the device measures on its own until pifVl53l1x_StopRanging().
	if (!pifVl53l1x_StartRanging(&g_vl53l1x)) return FALSE;

	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, REPORT_US, _taskReport, NULL, TRUE)) return FALSE;

	// Everything above can be had over the serial line from here on, so that trying a shorter
	// budget or a narrower field is a line typed in rather than a rebuild. "help" lists them.
	if (!pifLog_UseCommand(CMD_BUFFER_SIZE, c_cmd_table, "\nTOF> ")) return FALSE;

	if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;												// 500ms
	g_led_l._p_task->name = "LedL";
	pifLed_SBlinkOn(&g_led_l, 1 << 0);

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***            ex_vl53l1x            ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Mode=%s Budget=%ums Period=%ums Poll=%ums",
			_modeText(g_vl53l1x._distance_mode), (unsigned)g_vl53l1x._timing_budget,
			(unsigned)g_vl53l1x._inter_measurement, (unsigned)TOF_READ_MS);
	pifLog_Printf(LT_INFO, "Task=%d/%d  Type 'help' for the commands\n", pifTaskManager_Count(), TASK_SIZE);
	return TRUE;
}
