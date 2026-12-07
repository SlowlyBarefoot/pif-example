#include "app_port.h"


// The envelope crosses these, in tenths of a decibel below full scale. They turn into amplitudes
// through pifSoundLevel_FromDb(), which is what makes them worth setting in decibels: the gain of
// the HW-484 is whatever its potentiometer is turned to, so read the line the report task prints in
// the quiet room and with the sound to be caught, and move these between the two. The `threshold`
// command of the terminal does that without a rebuild.
#define SOUND_ON_DB				(-300)		// -30.0 dB of full scale
#define SOUND_OFF_DB			(-360)		// -36.0 dB

// A short attack so that a clap is not missed, and a release long enough that the gaps of a word or
// of a knock do not turn the state off and on again. The `envelope` command changes both.
#define SOUND_ATTACK_MS			20
#define SOUND_RELEASE_MS		250

// Once per 10 ms, which is twice in a window: no window is ever left waiting.
#define SOUND_ACQUIRE_US		10000
#define REPORT_US				1000000


PifSoundLevel g_sound;

// What the thresholds and the envelope are set to now, in the units the commands take them in. The
// module keeps them as amplitudes and time constants, so these are what is printed back.
static int16_t s_on_db = SOUND_ON_DB;
static int16_t s_off_db = SOUND_OFF_DB;
static uint16_t s_attack_ms = SOUND_ATTACK_MS;
static uint16_t s_release_ms = SOUND_RELEASE_MS;
static PifTask *s_p_report_task;


// Tenths of a decibel as text, "-30.5" from -305. The sign sits on the whole part, which is 0 for
// anything above -1 dB, so it is written in for those. The buffer is one, so only one of these goes
// in a line: the commands print a value at a time with LT_NONE.
static const char *_dbText(int16_t db)
{
	static char s_text[12];
	int16_t whole = db / 10, tenth = db % 10;

	if (tenth < 0) tenth = -tenth;
	pif_Printf(s_text, sizeof(s_text), "%s%d.%d", db < 0 && !whole ? "-" : "", whole, tenth);
	return s_text;
}

// Once a second, to set the thresholds by and to see that the sampling is keeping up. `report 0`
// stops it.
//   L    the envelope the thresholds see, and the same in decibels below full scale
//   RMS  the last window on its own, before the envelope
//   P    how far the last window went from the bias, which CLIP says reached full scale
//   DC   the bias of the amplifier, near 2048 on a 12-bit reading
//   DO   the comparator of the HW-484 for comparison, its threshold set by the potentiometer
//   DROP windows that finished before the acquire task took the one before them
static void _printLevel(void)
{
	pifLog_Printf(LT_INFO, "Level: L:%ld(%sdB)", (long)g_sound._level,
			_dbText(pifSoundLevel_ToDb(&g_sound, g_sound._level)));
	pifLog_Printf(LT_NONE, " RMS:%ld P:%ld DC:%ld S:%u DO:%d%s%s\n", (long)g_sound._rms,
			(long)g_sound._peak, (long)g_sound._dc, g_sound.parent._curr_state, portSoundDigital(),
			g_sound._clipped ? " CLIP" : "", g_sound._drop_count ? " DROP" : "");
}

#ifdef PIF_LOG_COMMAND

// "-30.0", "20", "+4.5" into tenths, without pulling the scanf of the C library in. A sign, digits,
// a point and one more digit; anything else is refused, so a typo is an error and not a 0.
static BOOL _tenths(const char *p_text, int32_t *p_value)
{
	int32_t value = 0;
	BOOL negative = FALSE, digit = FALSE;

	if (!p_text) return FALSE;
	if (*p_text == '-') {
		negative = TRUE;
		p_text++;
	}
	else if (*p_text == '+') p_text++;

	while (*p_text >= '0' && *p_text <= '9') {
		if (value > 100000) return FALSE;
		value = value * 10 + (*p_text - '0');
		p_text++;
		digit = TRUE;
	}
	value *= 10;
	if (*p_text == '.') {
		p_text++;
		if (*p_text >= '0' && *p_text <= '9') {
			value += *p_text - '0';
			p_text++;
			digit = TRUE;
		}
		// Anything past the first place is below what a tenth can hold, so it is dropped.
		while (*p_text >= '0' && *p_text <= '9') p_text++;
	}
	if (!digit || *p_text) return FALSE;
	*p_value = negative ? -value : value;
	return TRUE;
}

static void _printThreshold(void)
{
	pifLog_Printf(LT_INFO, "Threshold: on=%sdB", _dbText(s_on_db));
	pifLog_Printf(LT_NONE, " off=%sdB", _dbText(s_off_db));
	pifLog_Printf(LT_NONE, " (%ld / %ld of %ld)\n", (long)pifSoundLevel_FromDb(&g_sound, s_on_db),
			(long)pifSoundLevel_FromDb(&g_sound, s_off_db), (long)SOUND_FULL_SCALE);
}

// threshold [<on_db> <off_db>]
//   Decibels below full scale, as the report line prints them: `threshold -30.0 -36.0`. on must not
//   be below off; equal values leave no hysteresis. `threshold 0.0 0.0` puts the bar at full scale,
//   which is as close to turning the events off as this gets - pifSoundLevel has no way back to the
//   state before pifSoundLevel_SetThreshold() was first called.
static int _cmdThreshold(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	int32_t on_db, off_db;

	(void)p_entry;

	if (argc == 1) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (argc >= 2) {
		if (!_tenths(argv[0], &on_db) || !_tenths(argv[1], &off_db)) return PIF_LOG_CMD_INVALID_ARG;
		if (on_db > 0 || off_db > 0 || on_db < off_db) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifSoundLevel_SetThreshold(&g_sound, pifSoundLevel_FromDb(&g_sound, (int16_t)off_db),
				pifSoundLevel_FromDb(&g_sound, (int16_t)on_db))) return PIF_LOG_CMD_INVALID_ARG;

		s_on_db = (int16_t)on_db;
		s_off_db = (int16_t)off_db;
	}
	_printThreshold();
	return PIF_LOG_CMD_NO_ERROR;
}

// envelope [<attack_ms> <release_ms>]
//   Time constants, not delays: the envelope covers about two thirds of the way in one of these.
//   `envelope 0 0` makes it follow the RMS window for window, which shows what the envelope is for.
static int _cmdEnvelope(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	int32_t attack, release;

	(void)p_entry;

	if (argc == 1) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (argc >= 2) {
		if (!_tenths(argv[0], &attack) || !_tenths(argv[1], &release)) return PIF_LOG_CMD_INVALID_ARG;
		attack /= 10;
		release /= 10;
		if (attack < 0 || attack > 65535 || release < 0 || release > 65535) return PIF_LOG_CMD_INVALID_ARG;
		if (!pifSoundLevel_SetEnvelope(&g_sound, (uint16_t)attack, (uint16_t)release))
			return PIF_LOG_CMD_INVALID_ARG;

		s_attack_ms = (uint16_t)attack;
		s_release_ms = (uint16_t)release;
	}
	pifLog_Printf(LT_INFO, "Envelope: attack=%ums release=%ums\n", s_attack_ms, s_release_ms);
	return PIF_LOG_CMD_NO_ERROR;
}

// level
//   The report line now, instead of waiting for the next second.
static int _cmdLevel(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

	_printLevel();
	return PIF_LOG_CMD_NO_ERROR;
}

// report [0|1]
//   The line every second scrolls over whatever is being typed. This stops it; `level` then gives
//   the same numbers on demand.
static int _cmdReport(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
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
//   Forgets the window being filled and the envelope and goes back to OFF, without calling the
//   change event. The drop count goes with it.
static int _cmdReset(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

	pifSoundLevel_InitialState(&g_sound);
	portSoundLed(OFF);
	pifLog_Print(LT_INFO, "Reset\n");
	return PIF_LOG_CMD_NO_ERROR;
}

const PifLogCmdEntry c_cmd_table[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", "[<switch> <0|1>]" },
	{ "threshold", _cmdThreshold, "Where the state turns over", "[<on_db> <off_db>]" },
	{ "envelope", _cmdEnvelope, "How fast the level follows", "[<attack_ms> <release_ms>]" },
	{ "level", _cmdLevel, "Loudness now", NULL },
	{ "report", _cmdReport, "The line every second", "[0|1]" },
	{ "reset", _cmdReset, "Forget the window and go OFF", NULL },

	{ NULL, NULL, NULL, NULL }
};

#endif	// PIF_LOG_COMMAND

// The state turns ON when the envelope passes the high threshold and OFF when it falls below the
// low one. The release time holds the fall off for a moment, so a clap gives one ON and one OFF
// rather than a burst of both.
static void _evtSoundLevel(PifSensor *p_owner, SWITCH state, PifSensorValueP p_value, PifContext *p_context)
{
	int32_t level = *(int32_t *)p_value;

	(void)p_context;

	portSoundLed(state);
	pifLog_Printf(LT_INFO, "Sound: DC:%u S:%u L:%ld(%sdB) P:%ld", p_owner->_id, state, (long)level,
			_dbText(pifSoundLevel_ToDb(&g_sound, level)), (long)g_sound._peak);
}

static uint32_t _taskReport(PifTask *p_task)
{
	(void)p_task;

	_printLevel();
	return 0;
}

BOOL appSetup()
{
	PifTask *p_task;

	if (!pifSoundLevel_SetEnvelope(&g_sound, SOUND_ATTACK_MS, SOUND_RELEASE_MS)) return FALSE;

	if (!pifSoundLevel_SetThreshold(&g_sound, pifSoundLevel_FromDb(&g_sound, SOUND_OFF_DB),
			pifSoundLevel_FromDb(&g_sound, SOUND_ON_DB))) return FALSE;

	p_task = pifSoundLevel_AttachTaskAcquire(&g_sound, PIF_ID_AUTO, TM_PERIOD, SOUND_ACQUIRE_US, TRUE);
	if (!p_task) return FALSE;
	p_task->name = "Sound";

	pifSensor_AttachEvtChange(&g_sound.parent, _evtSoundLevel, NULL);

	s_p_report_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, REPORT_US, _taskReport, NULL, TRUE);
	if (!s_p_report_task) return FALSE;
	s_p_report_task->name = "Report";

#ifdef PIF_LOG_COMMAND
	if (!pifLog_UseCommand(32, c_cmd_table, "\nSound> ")) return FALSE;						// 32bytes
#endif

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***           ex_sound_level         ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Rate=%luHz Window=%u(%lums) FullScale=%ld\n", (unsigned long)SOUND_RATE_HZ,
			(unsigned)SOUND_WINDOW, (unsigned long)(1000UL * SOUND_WINDOW / SOUND_RATE_HZ),
			(long)SOUND_FULL_SCALE);
	pifLog_Printf(LT_INFO, "Threshold: on=%sdB", _dbText(s_on_db));
	pifLog_Printf(LT_NONE, " off=%sdB", _dbText(s_off_db));
	pifLog_Printf(LT_NONE, " (%ld / %ld)\n", (long)pifSoundLevel_FromDb(&g_sound, s_on_db),
			(long)pifSoundLevel_FromDb(&g_sound, s_off_db));
	pifLog_Printf(LT_INFO, "Envelope: attack=%ums release=%ums\n", s_attack_ms, s_release_ms);
	pifLog_Printf(LT_INFO, "Task=%d/%d\n", pifTaskManager_Count(), TASK_SIZE);
#ifdef PIF_LOG_COMMAND
	pifLog_Print(LT_INFO, "Type help for the commands\n");
#endif
	return TRUE;
}
