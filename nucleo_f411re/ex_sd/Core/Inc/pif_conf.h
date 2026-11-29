#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

#ifdef DEBUG
	#define PIF_DEBUG
#endif

//#define PIF_STATIC_INLINE			static inline

//#define PIF_WEAK							__attribute__ ((weak))

// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL

// -------- pifGpsNmea ---------------------------

//#define PIF_GPS_NMEA_VALUE_SIZE			32
//#define PIF_GPS_NMEA_TEXT_SIZE			64

// -------- pifKeypad ----------------------------

//#define PIF_KEYPAD_DEFAULT_HOLD_TIME		100
//#define PIF_KEYPAD_DEFAULT_LONG_TIME		1000
//#define PIF_KEYPAD_DEFAULT_DOUBLE_TIME	300

// -------- pifLog -------------------------------

//#define PIF_NO_LOG
#define PIF_LOG_COMMAND

/* pifLog_Printf() hands the formatter PIF_LOG_LINE_SIZE minus the 10 bytes of the line prefix, and a
 * conversion that does not fit in what is left is dropped whole rather than cut short -- the line then reads
 * as if the value were empty. The card diagnostics run past the default 80. */
#define PIF_LOG_LINE_SIZE					128

// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS

// -------- pifTimer -----------------------------

//#define PIF_PWM_MAX_DUTY					1000


#endif  // PIF_CONF_H
