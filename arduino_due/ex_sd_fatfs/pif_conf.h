#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))

#define PIF_USE_PRINTF_FLOAT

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

// "ls" puts a long file name, its size and its date on one line, which the 80 of the default would cut.
#define PIF_LOG_LINE_SIZE					128

// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS

// -------- pifTimer -----------------------------

//#define PIF_PWM_MAX_DUTY					1000


// -------- pif_fatfs ---------------------------

// FatFs on the card through pifSd_, in pif/source/storage/pif_fatfs.c. It also answers get_fattime() and,
// with _USE_LFN, ff_convert() and ff_wtoupper(), which FatFs has no other way to reach.
#define PIF_USE_FATFS


#endif  // PIF_CONF_H
