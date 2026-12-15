#include "app_port.h"

#include <stdlib.h>


// How often the movement is read. The chip adds up what it sees between one read and the next, so
// this is not a sampling rate that can miss something: it is how finely the movement is cut up.
// Short enough that a fast turn does not run the counters over, long enough to leave the bus alone.
#define FLOW_READ_MS			10

// Which way the axes of the chip are to run. The chip is looking down, so x and y of the picture
// are x and y of the floor; PMW3901_ORIENTATION_NONE is the chip's own, and the three bits turn
// them round or swap them to suit how the board is mounted. Section 5 of the README says how to
// find the right one with the board in your hand.
#define FLOW_ORIENTATION		PMW3901_ORIENTATION_NONE

// Height of the lens above the floor, in mm, until the height command changes it. The counts the
// chip gives are an angle, so nothing becomes a distance without this.
#define FLOW_HEIGHT_MM			100

// Counts the chip gives for one radian of movement, until a calibration or the cal set command
// changes it. 0 means the distance is not worked out at all and the report prints counts alone.
// It belongs to the lens, not to the chip, so a figure from another board is a guess.
#define FLOW_SCALE				0

#define REPORT_US				1000000

// The command line, in 48 bytes. The longest of the commands below is "orient swap x y", which is
// well inside it.
#define CMD_BUFFER_SIZE			48


PifSpiPort g_spi_port;
PifLed g_led_l;
PifPmw3901 g_pmw3901;

static uint16_t s_count;					// Readings since the last report
static uint16_t s_good;						// Of those, the ones worth having
static uint16_t s_errors;					// Reads that failed since then
static BOOL s_valid = TRUE;					// Whether the reading before this one was worth having
static PifPmw3901Motion s_last;

static int32_t s_sec_x, s_sec_y;			// Counts since the last report
static int32_t s_sum_x, s_sum_y;			// Counts since the last zero

// What turns counts into millimetres. The height is the application's to know -- a rangefinder
// would give it on a drone - and the scale belongs to the lens in front of the chip.
static uint16_t s_height_mm = FLOW_HEIGHT_MM;
static uint32_t s_scale = FLOW_SCALE;		// counts per radian

// A calibration is nothing but the counters above, read at two moments. It holds the chip's own
// axes, so sliding the board along x and then along y calibrates both from one scale.
static BOOL s_cal;
static int32_t s_cal_x, s_cal_y;


// atoi() cannot tell a number from a word: it reads both "0" and "fast" as 0. That matters here,
// where 0 is a setting of its own.
static BOOL _number(const char *p_text, long *p_value)
{
	char *p_end;

	*p_value = strtol(p_text, &p_end, 10);
	return p_end != p_text && !*p_end;
}

static BOOL _hex(const char *p_text, long *p_value)
{
	char *p_end;

	*p_value = strtol(p_text, &p_end, 16);
	return p_end != p_text && !*p_end;
}

// The chip, or the driver ahead of it, refused. pif_error says which: E_INVALID_PARAM for a
// setting that is not one, E_TRANSFER_FAILED for a bus that did not answer.
static int _failed(const char *p_what)
{
	pifLog_Printf(LT_NONE, "  %s refused, error %u\n", p_what, (unsigned)pif_error);
	return PIF_LOG_CMD_NO_ERROR;
}

// How far the board moved along the floor, in mm, for a number of counts. 0 while there is no
// scale to work it out with, which the caller checks for itself.
static int32_t _toMillimetres(int32_t counts)
{
	if (!s_scale) return 0;
	// counts / scale is the angle in radians, and the angle times the height is the distance. The
	// multiplication comes first so that the division is not done on an angle rounded to nothing.
	return (int32_t)(((int64_t)counts * (int32_t)s_height_mm) / (int32_t)s_scale);
}

static void _printOrientation(uint8_t orientation)
{
	pifLog_Printf(LT_NONE, "  Orientation=0x%02X%s%s%s\n", (unsigned)orientation,
			(orientation & PMW3901_ORIENTATION_SWAP_XY) ? " swap" : "",
			(orientation & PMW3901_ORIENTATION_INVERT_X) ? " x" : "",
			(orientation & PMW3901_ORIENTATION_INVERT_Y) ? " y" : "");
}


// ----- Commands --------------------------------------------------------------------------------

// flow [zero | reg <hex>]
static int _cmdFlow(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifPmw3901 *p_flow = (PifPmw3901 *)p_entry->p_context;
	long value;
	uint8_t data;

	if (!argc) {
		pifLog_Printf(LT_NONE, "  Rev=%u Read=%ums Height=%umm Scale=%lu\n",
				(unsigned)p_flow->_revision, (unsigned)FLOW_READ_MS, (unsigned)s_height_mm,
				(unsigned long)s_scale);
		_printOrientation(p_flow->_orientation);
		pifLog_Printf(LT_NONE, "  Last X:%d Y:%d Sq:%u Sh:0x%02X%02X %s\n",
				(int)s_last.delta_x, (int)s_last.delta_y, (unsigned)s_last.squal,
				(unsigned)s_last.shutter_upper, (unsigned)s_last.shutter_lower,
				s_last.valid ? "ok" : (s_last.motion ? "weak" : "still"));
		pifLog_Printf(LT_NONE, "  Sum X:%ld Y:%ld\n", (long)s_sum_x, (long)s_sum_y);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "zero")) {
		s_sum_x = 0;
		s_sum_y = 0;
		pifLog_Print(LT_NONE, "  Sum X:0 Y:0\n");
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "reg")) {
		if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
		if (!_hex(argv[1], &value) || value < 0 || value > 0x7F) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifPmw3901_ReadRegister(p_flow, (uint8_t)value, &data)) return _failed("read");
		pifLog_Printf(LT_NONE, "  [0x%02X] = 0x%02X\n", (unsigned)value, (unsigned)data);
		return PIF_LOG_CMD_NO_ERROR;
	}

	return PIF_LOG_CMD_INVALID_ARG;
}

// orient [none | swap | x | y] ...
static int _cmdOrient(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	PifPmw3901 *p_flow = (PifPmw3901 *)p_entry->p_context;
	uint8_t orientation = 0;
	int i;

	if (!argc) {
		_printOrientation(p_flow->_orientation);
		return PIF_LOG_CMD_NO_ERROR;
	}

	// The words add up, so "orient swap y" is one setting and not two.
	for (i = 0; i < argc; i++) {
		if (!pif_StrCaseCmp(argv[i], "none")) continue;
		else if (!pif_StrCaseCmp(argv[i], "swap")) orientation |= PMW3901_ORIENTATION_SWAP_XY;
		else if (!pif_StrCaseCmp(argv[i], "x")) orientation |= PMW3901_ORIENTATION_INVERT_X;
		else if (!pif_StrCaseCmp(argv[i], "y")) orientation |= PMW3901_ORIENTATION_INVERT_Y;
		else return PIF_LOG_CMD_INVALID_ARG;
	}

	if (!pifPmw3901_SetOrientation(p_flow, orientation)) return _failed("orient");
	_printOrientation(p_flow->_orientation);
	return PIF_LOG_CMD_NO_ERROR;
}

// height [<mm>]
static int _cmdHeight(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	long value;

	(void)p_entry;

	if (argc) {
		// Under 80mm the chip is inside its own near limit and sees nothing it can measure.
		if (!_number(argv[0], &value) || value < 80 || value > 10000) return PIF_LOG_CMD_INVALID_ARG;
		s_height_mm = (uint16_t)value;
	}

	pifLog_Printf(LT_NONE, "  Height=%umm Scale=%lu\n", (unsigned)s_height_mm, (unsigned long)s_scale);
	return PIF_LOG_CMD_NO_ERROR;
}

// cal [start | stop <mm> | set <counts>]
static int _cmdCal(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	long value;
	int32_t moved, counts;

	(void)p_entry;

	if (!argc) {
		pifLog_Printf(LT_NONE, "  Scale=%lu counts/rad Height=%umm Running=%s\n",
				(unsigned long)s_scale, (unsigned)s_height_mm, s_cal ? "yes" : "no");
		if (s_cal) {
			pifLog_Printf(LT_NONE, "  So far X:%ld Y:%ld\n", (long)(s_sum_x - s_cal_x),
					(long)(s_sum_y - s_cal_y));
		}
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "start")) {
		s_cal_x = s_sum_x;
		s_cal_y = s_sum_y;
		s_cal = TRUE;
		pifLog_Printf(LT_NONE, "  Slide the board one way at %umm, then: cal stop <mm>\n",
				(unsigned)s_height_mm);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "stop")) {
		if (!s_cal) {
			pifLog_Print(LT_NONE, "  Nothing to stop.\n");
			return PIF_LOG_CMD_NO_ERROR;
		}
		if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
		if (!_number(argv[1], &value) || value < 10 || value > 10000) return PIF_LOG_CMD_INVALID_ARG;

		s_cal = FALSE;
		moved = (int32_t)value;

		// Whichever axis moved further is the one that was slid; the other one is the wobble of a
		// hand. Counts are signed, and sliding the board backwards is as good as forwards.
		counts = s_sum_x - s_cal_x;
		if (counts < 0) counts = -counts;
		value = s_sum_y - s_cal_y;
		if (value < 0) value = -value;
		pifLog_Printf(LT_NONE, "  Counted X:%ld Y:%ld over %ldmm at %umm\n",
				(long)counts, (long)value, (long)moved, (unsigned)s_height_mm);
		if (value > counts) counts = (int32_t)value;

		if (counts < 10) {
			pifLog_Print(LT_NONE, "  Too few counts to go on. Was the board moved?\n");
			return PIF_LOG_CMD_NO_ERROR;
		}

		// The angle the board swept is the distance over the height, so the counts for one radian
		// are the counts divided by that.
		s_scale = (uint32_t)(((int64_t)counts * (int32_t)s_height_mm) / moved);
		pifLog_Printf(LT_NONE, "  Scale=%lu counts/rad\n", (unsigned long)s_scale);
		return PIF_LOG_CMD_NO_ERROR;
	}

	if (!pif_StrCaseCmp(argv[0], "set")) {
		if (argc < 2) return PIF_LOG_CMD_TOO_FEW_ARGS;
		if (!_number(argv[1], &value) || value < 0 || value > 1000000) return PIF_LOG_CMD_INVALID_ARG;
		s_scale = (uint32_t)value;
		pifLog_Printf(LT_NONE, "  Scale=%lu counts/rad\n", (unsigned long)s_scale);
		return PIF_LOG_CMD_NO_ERROR;
	}

	return PIF_LOG_CMD_INVALID_ARG;
}

const PifLogCmdEntry c_cmd_table[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", NULL },
	{ "flow", _cmdFlow, "Sensor", "[zero | reg <hex>]", &g_pmw3901 },
	{ "orient", _cmdOrient, "Which way the axes run", "[none | swap | x | y] ...", &g_pmw3901 },
	{ "height", _cmdHeight, "Height of the lens", "[<mm>]", &g_pmw3901 },
	{ "cal", _cmdCal, "Counts for one radian", "[start | stop <mm> | set <counts>]", &g_pmw3901 },

	{ NULL, NULL, NULL, NULL }
};


// One of these every FLOW_READ_MS, whether or not the chip saw anything: a reading of no movement
// is the floor standing still, which is as much a measurement as any other. The line is only
// written when the reading stops being worth having or starts again, since 100 lines a second
// would fill the log and say nothing new.
static void _evtPmw3901Read(PifPmw3901 *p_owner, BOOL result, const PifPmw3901Motion *p_motion)
{
	(void)p_owner;

	if (!result) {
		// A transfer failed. p_motion still carries the reading before it, so it is not counted.
		s_errors++;
		return;
	}

	s_count++;
	s_last = *p_motion;

	if (p_motion->valid) {
		s_good++;
		s_sec_x += p_motion->delta_x;
		s_sec_y += p_motion->delta_y;
		s_sum_x += p_motion->delta_x;
		s_sum_y += p_motion->delta_y;
	}

	// Movement of nothing is not a surface the chip cannot see, so a still floor is left alone
	// here: only a reading that had movement in it and could not be trusted is worth saying.
	if (p_motion->motion && p_motion->valid != s_valid) {
		s_valid = p_motion->valid;
		pifLog_Printf(LT_INFO, "Surface: %s Sq:%u Sh:0x%02X%02X", s_valid ? "seen" : "lost",
				(unsigned)p_motion->squal, (unsigned)p_motion->shutter_upper,
				(unsigned)p_motion->shutter_lower);
	}
}

// Once a second.
//   X, Y  counts in the last second, along the axes the orientation leaves the chip with
//   Sq    features the last reading was made of. Few means little to go on
//   Sh    how long the shutter was open. Wide open with few features is a surface too far or too dark
//   N     readings in the last second / of those the ones worth having / reads that failed
//   Sum   counts since the last flow zero, and what they come to in mm when a scale is known
static uint32_t _taskReport(PifTask *p_task)
{
	(void)p_task;

	if (s_scale) {
		pifLog_Printf(LT_INFO, "Flow: X:%ld Y:%ld Sq:%u Sh:0x%02X%02X N:%u/%u/%u Sum X:%ldmm Y:%ldmm",
				(long)s_sec_x, (long)s_sec_y, (unsigned)s_last.squal, (unsigned)s_last.shutter_upper,
				(unsigned)s_last.shutter_lower, (unsigned)s_count, (unsigned)s_good, (unsigned)s_errors,
				(long)_toMillimetres(s_sum_x), (long)_toMillimetres(s_sum_y));
	}
	else {
		pifLog_Printf(LT_INFO, "Flow: X:%ld Y:%ld Sq:%u Sh:0x%02X%02X N:%u/%u/%u Sum X:%ld Y:%ld",
				(long)s_sec_x, (long)s_sec_y, (unsigned)s_last.squal, (unsigned)s_last.shutter_upper,
				(unsigned)s_last.shutter_lower, (unsigned)s_count, (unsigned)s_good, (unsigned)s_errors,
				(long)s_sum_x, (long)s_sum_y);
	}

	s_sec_x = 0;
	s_sec_y = 0;
	s_count = 0;
	s_good = 0;
	s_errors = 0;
	return 0;
}

BOOL appSetup()
{
	// Resets the chip, walks the register list it has to be given before it can see anything, and
	// checks the product ID. It holds the CPU for about a third of a second doing it, most of that
	// two waits the list itself asks for, which is why it is here and not in a task.
	if (!pifPmw3901_Init(&g_pmw3901, PIF_ID_AUTO, &g_spi_port, NULL)) return FALSE;

	// The list sets the orientation on its way past, so this is said after it and not before.
	if (!pifPmw3901_SetOrientation(&g_pmw3901, FLOW_ORIENTATION)) return FALSE;

	if (!pifPmw3901_AttachTaskForReading(&g_pmw3901, PIF_ID_AUTO, FLOW_READ_MS, _evtPmw3901Read, TRUE, NULL))
		return FALSE;
	// After the task exists: the interrupt brings that task forward and has nothing to bring
	// forward before it.
	portPmw3901AttachInterrupt();

	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, REPORT_US, _taskReport, NULL, TRUE)) return FALSE;

	// The height and the scale can be had over the serial line from here on, so that calibrating
	// the lens is a line typed in rather than a rebuild. "help" lists the commands.
	if (!pifLog_UseCommand(CMD_BUFFER_SIZE, c_cmd_table, "\nFLOW> ")) return FALSE;

	if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;												// 500ms
	g_led_l._p_task->name = "LedL";
	pifLed_SBlinkOn(&g_led_l, 1 << 0);

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***            ex_pmw3901            ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Rev=%u Read=%ums Orientation=0x%02X Height=%umm Scale=%lu",
			(unsigned)g_pmw3901._revision, (unsigned)FLOW_READ_MS, (unsigned)g_pmw3901._orientation,
			(unsigned)s_height_mm, (unsigned long)s_scale);
	pifLog_Printf(LT_INFO, "Task=%d/%d  Type 'help' for the commands\n", pifTaskManager_Count(), TASK_SIZE);
	return TRUE;
}
