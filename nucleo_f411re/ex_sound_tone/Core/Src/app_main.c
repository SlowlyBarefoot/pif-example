#include "app_port.h"

#include <math.h>


// A peak counts as a tone when its power stands this many times above the mean power of the rest of
// the band. While the state is ON the multiple drops to TONE_RELEASE of itself, which is what keeps
// a wavering whistle from turning the state on and off again. The `detect` command changes both.
#define TONE_THRESHOLD			4.0f
#define TONE_RELEASE			0.7f
// And it must reach this amplitude whatever the floor is, on the scale of the readings: 2047 is full
// scale on a 12-bit input around its bias. It is the test that does most of the work when the band
// is narrow, and the A of the report line is written in the same units: read that line with the
// whistle and without it, and put this between the two.
#define TONE_MIN_AMPLITUDE		60

// Once per 10 ms, which is shorter than the hop of 128 samples (16 ms): no analysis waits. A hop
// shorter than this does not make the answer come faster, because the task is what runs the search.
#define TONE_ACQUIRE_US			10000
#define REPORT_US				1000000


PifSoundTone g_tone;
PifTimerManager g_timer_1ms;

// What the band and the detection are set to now. They are kept here because the `band` command
// builds the instance again and has to put them back.
static float s_min_hz = TONE_MIN_HZ;
static float s_max_hz = TONE_MAX_HZ;
static float s_threshold = TONE_THRESHOLD;
static float s_release = TONE_RELEASE;
static int32_t s_min_amplitude = TONE_MIN_AMPLITUDE;
static uint16_t s_bin_count;
static PifTask *s_p_report_task;

static void _evtSoundTone(PifSensor *p_owner, SWITCH state, PifSensorValueP p_value, PifContext *p_context);


// The amplitude a power came from, the inverse of the (A * window / 4)^2 that a tone right on a bin
// reaches. Power runs to 10^10 and would not fit a long, and an amplitude is what TONE_MIN_AMPLITUDE
// is set in, so the report is in these.
static int32_t _amplitude(float power)
{
	if (power <= 0.0f) return 0;
	return (int32_t)(4.0f * sqrtf(power) / TONE_WINDOW + 0.5f);
}

// How far the peak stands above the floor, which is what TONE_THRESHOLD is compared against.
static int32_t _ratio(void)
{
	float ratio;

	if (g_tone._floor <= 0.0f) return 0;
	ratio = g_tone._power / g_tone._floor;
	if (ratio > 9999.0f) ratio = 9999.0f;
	return (int32_t)ratio;
}

// A float as text to two places, "31.25". pifLog_Printf has no %f, and the buffer is one, so only
// one of these goes in a line: the commands print a value at a time with LT_NONE.
static const char *_fixed(float value)
{
	static char s_text[16];
	long scaled = (long)(value * 100.0f + (value < 0.0f ? -0.5f : 0.5f));
	long whole = scaled / 100, part = (scaled < 0 ? -scaled : scaled) % 100;

	pif_Printf(s_text, sizeof(s_text), "%s%ld.%02ld", scaled < 0 && !whole ? "-" : "", whole, part);
	return s_text;
}

// "4.0", "700", "-0.5" into a float, without pulling the scanf of the C library in. A sign, digits,
// a point and digits; anything else is refused, so a typo is an error and not a 0.
static BOOL _number(const char *p_text, float *p_value)
{
	float value = 0.0f, scale = 0.1f;
	BOOL negative = FALSE, digit = FALSE;

	if (!p_text) return FALSE;
	if (*p_text == '-') {
		negative = TRUE;
		p_text++;
	}
	else if (*p_text == '+') p_text++;

	while (*p_text >= '0' && *p_text <= '9') {
		value = value * 10.0f + (*p_text - '0');
		p_text++;
		digit = TRUE;
	}
	if (*p_text == '.') {
		p_text++;
		while (*p_text >= '0' && *p_text <= '9') {
			value += (*p_text - '0') * scale;
			scale *= 0.1f;
			p_text++;
			digit = TRUE;
		}
	}
	if (!digit || *p_text) return FALSE;
	*p_value = negative ? -value : value;
	return TRUE;
}

static void _printBand(void)
{
	pifLog_Printf(LT_INFO, "Band: %ld-%ldHz", (long)s_min_hz, (long)s_max_hz);
	pifLog_Printf(LT_NONE, " bins=%u/%u", s_bin_count, (unsigned)TONE_BIN_CAPACITY);
	pifLog_Printf(LT_NONE, " res=%sHz", _fixed(g_tone._resolution_hz));
	pifLog_Printf(LT_NONE, " hop=%u\n", g_tone._hop);
}

static void _printTone(void)
{
	pifLog_Printf(LT_INFO, "Band: F:%ldHz A:%ld Floor:%ld R:%ld DC:%ld N:%lu\n", (long)g_tone._tone_hz,
			(long)_amplitude(g_tone._power), (long)_amplitude(g_tone._floor), (long)_ratio(),
			(long)g_tone._dc, (unsigned long)g_tone._analysis_count);
}

#ifdef PIF_LOG_COMMAND

// The band is changed by building the instance again, because the bins it keeps are the band. The
// sampling interrupt writes into that instance, so it is stopped first. The acquire task lives in
// the task manager and points back here, so it survives untouched; the change event does not, and
// neither do the detection settings, so both are put back.
static BOOL _setBand(float min_hz, float max_hz)
{
	PifId id = g_tone.parent._id;
	uint16_t hop = g_tone._hop;

	portToneSampling(OFF);

	// Nothing is lost when this fails: the parameters and the capacity are checked before the
	// instance is touched, so the old band is still there to go back to.
	if (!pifSoundTone_Init(&g_tone, id, TONE_RATE_HZ, TONE_WINDOW, g_tone_samples, min_hz, max_hz,
			g_tone_bins, TONE_BIN_CAPACITY)) {
		portToneSampling(ON);
		return FALSE;
	}

	s_min_hz = min_hz;
	s_max_hz = max_hz;
	s_bin_count = pifSoundTone_BinCount(TONE_RATE_HZ, TONE_WINDOW, min_hz, max_hz);

	if (!pifSoundTone_SetDetect(&g_tone, s_threshold, s_release, s_min_amplitude)) return FALSE;
	if (!pifSoundTone_SetHop(&g_tone, hop)) return FALSE;
	pifSensor_AttachEvtChange(&g_tone.parent, _evtSoundTone, NULL);
	portToneLed(OFF);

	portToneSampling(ON);
	return TRUE;
}

// band [<min_hz> <max_hz>]
//   `band 697 697` is one bin and the two shoulders its windowed power needs, which is what a DTMF
//   row tone or any single tone to watch for wants. A band wider than the buffer says so instead of
//   half working.
static int _cmdBand(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	float min_hz, max_hz;
	uint16_t bins;

	(void)p_entry;

	if (argc == 1) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (argc >= 2) {
		if (!_number(argv[0], &min_hz) || !_number(argv[1], &max_hz)) return PIF_LOG_CMD_INVALID_ARG;

		bins = pifSoundTone_BinCount(TONE_RATE_HZ, TONE_WINDOW, min_hz, max_hz);
		if (!bins) {
			pifLog_Printf(LT_WARN, "Band: out of range, 0 to %ldHz\n", (long)(TONE_RATE_HZ / 2 - 1));
			return PIF_LOG_CMD_INVALID_ARG;
		}
		if (bins > TONE_BIN_CAPACITY) {
			pifLog_Printf(LT_WARN, "Band: %u bins, the buffer holds %u\n", bins,
					(unsigned)TONE_BIN_CAPACITY);
			return PIF_LOG_CMD_INVALID_ARG;
		}
		if (!_setBand(min_hz, max_hz)) return PIF_LOG_CMD_INVALID_ARG;
	}
	_printBand();
	return PIF_LOG_CMD_NO_ERROR;
}

// hop [<samples>]
//   Shorter answers sooner and costs only the search, not the DFT. Below what TONE_ACQUIRE_US is
//   worth in samples (80 here) it stops making a difference: the task is what runs the search.
static int _cmdHop(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	float hop;

	(void)p_entry;

	if (argc >= 1) {
		if (!_number(argv[0], &hop) || hop < 1.0f || hop > (float)TONE_WINDOW) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifSoundTone_SetHop(&g_tone, (uint16_t)hop)) return PIF_LOG_CMD_INVALID_ARG;
	}
	pifLog_Printf(LT_INFO, "Hop: %u samples", g_tone._hop);
	pifLog_Printf(LT_NONE, " (%sms, task every %lums)\n",
			_fixed(1000.0f * g_tone._hop / TONE_RATE_HZ), (unsigned long)(TONE_ACQUIRE_US / 1000));
	return PIF_LOG_CMD_NO_ERROR;
}

// detect [<threshold> <release> <amplitude>]
//   threshold above 1, release above 0 and at most 1, amplitude 0 or more. `detect 4.0 1.0 0` takes
//   the hysteresis and the amplitude test away, which is the quickest way to see what each does.
static int _cmdDetect(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	float threshold, release, amplitude;

	(void)p_entry;

	if (argc >= 1 && argc < 3) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (argc >= 3) {
		if (!_number(argv[0], &threshold) || !_number(argv[1], &release) ||
				!_number(argv[2], &amplitude)) return PIF_LOG_CMD_INVALID_ARG;
		if (amplitude < 0.0f) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifSoundTone_SetDetect(&g_tone, threshold, release, (int32_t)amplitude))
			return PIF_LOG_CMD_INVALID_ARG;

		s_threshold = threshold;
		s_release = release;
		s_min_amplitude = (int32_t)amplitude;
	}
	pifLog_Printf(LT_INFO, "Detect: threshold=%s", _fixed(s_threshold));
	pifLog_Printf(LT_NONE, " release=%s", _fixed(s_release));
	pifLog_Printf(LT_NONE, " amplitude=%ld\n", (long)s_min_amplitude);
	return PIF_LOG_CMD_NO_ERROR;
}

// tone
//   The report line now, instead of waiting for the next second.
static int _cmdTone(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

	_printTone();
	return PIF_LOG_CMD_NO_ERROR;
}

// report [0|1]
//   The line every second scrolls over whatever is being typed. This stops it; `tone` then gives
//   the same numbers on demand.
static int _cmdReport(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	(void)p_entry;

	if (argc >= 1) {
		if (argv[0][1]) return PIF_LOG_CMD_INVALID_ARG;
		else if (argv[0][0] == '0') pifTask_Pause(s_p_report_task);
		else if (argv[0][0] == '1') pifTask_Restart(s_p_report_task);
		else return PIF_LOG_CMD_INVALID_ARG;
	}
	pifLog_Printf(LT_INFO, "Report: %s\n", s_p_report_task->_pause ? "off" : "on");
	return PIF_LOG_CMD_NO_ERROR;
}

// reset
//   Empties the window and goes back to OFF without calling the change event. Nothing is reported
//   again until the DFT window has filled, 32 ms later.
static int _cmdReset(int argc, char *argv[], const PifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

	portToneSampling(OFF);
	pifSoundTone_InitialState(&g_tone);
	portToneSampling(ON);

	portToneLed(OFF);
	pifLog_Print(LT_INFO, "Reset\n");
	return PIF_LOG_CMD_NO_ERROR;
}

const PifLogCmdEntry c_cmd_table[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", "[<switch> <0|1>]" },
	{ "band", _cmdBand, "Band searched", "[<min_hz> <max_hz>]" },
	{ "hop", _cmdHop, "Samples between analyses", "[<samples>]" },
	{ "detect", _cmdDetect, "When a peak counts as a tone", "[<threshold> <release> <amplitude>]" },
	{ "tone", _cmdTone, "Band report now", NULL },
	{ "report", _cmdReport, "The line every second", "[0|1]" },
	{ "reset", _cmdReset, "Empty the window and go OFF", NULL },

	{ NULL, NULL, NULL, NULL }
};

#endif	// PIF_LOG_COMMAND

// The frequency is interpolated between the bins, so it is finer than the 31.25 Hz they are apart.
static void _evtSoundTone(PifSensor *p_owner, SWITCH state, PifSensorValueP p_value, PifContext *p_context)
{
	float hz = *(float*)p_value;

	(void)p_context;

	portToneLed(state);
	pifLog_Printf(LT_INFO, "Tone: DC:%u S:%u F:%ldHz A:%ld R:%ld", p_owner->_id, state, (long)hz,
			(long)_amplitude(g_tone._power), (long)_ratio());
}

// Once a second, to set TONE_MIN_AMPLITUDE and TONE_THRESHOLD by. `report 0` stops it.
//   F      the strongest bin of the band, placed between the bins
//   A      its power as the amplitude a tone on a bin would have reached
//   Floor  the mean power of the rest of the band, in the same amplitude
//   R      A over Floor in power, which TONE_THRESHOLD is the bar for
//   DC     the bias the readings sit on, which is taken out before the DFT
//   N      analyses done so far; it stops climbing when the sampling stops
static uint32_t _taskReport(PifTask *p_task)
{
	(void)p_task;

	_printTone();
	return 0;
}

BOOL appSetup()
{
	PifTask *p_task;

	if (!pifSoundTone_SetDetect(&g_tone, TONE_THRESHOLD, TONE_RELEASE, TONE_MIN_AMPLITUDE)) return FALSE;
	s_bin_count = pifSoundTone_BinCount(TONE_RATE_HZ, TONE_WINDOW, TONE_MIN_HZ, TONE_MAX_HZ);

	p_task = pifSoundTone_AttachTaskAcquire(&g_tone, PIF_ID_AUTO, TM_PERIOD, TONE_ACQUIRE_US, TRUE);
	if (!p_task) return FALSE;
	p_task->name = "Tone";

	pifSensor_AttachEvtChange(&g_tone.parent, _evtSoundTone, NULL);

	s_p_report_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, REPORT_US, _taskReport, NULL, TRUE);
	if (!s_p_report_task) return FALSE;
	s_p_report_task->name = "Report";

#ifdef PIF_LOG_COMMAND
	if (!pifLog_UseCommand(32, c_cmd_table, "\nTone> ")) return FALSE;						// 32bytes
#endif

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***            ex_sound_tone         ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "AO=%s Rate=%luHz Window=%u(%lums)\n", SOUND_AO_PIN,
			(unsigned long)TONE_RATE_HZ, (unsigned)TONE_WINDOW,
			(unsigned long)(1000UL * TONE_WINDOW / TONE_RATE_HZ));
	_printBand();
	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d\n", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
#ifdef PIF_LOG_COMMAND
	pifLog_Print(LT_INFO, "Type help for the commands\n");
#endif
	return TRUE;
}
