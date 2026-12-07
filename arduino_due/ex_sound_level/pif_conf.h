#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL
//#define PIF_COLLECT_SIGNAL_SOUND_LEVEL


// -------- pifLog -------------------------------

//#define PIF_NO_LOG

// The command line of the log, on the same serial port the report goes out on. app_main.cpp builds a
// table on it: threshold, envelope, level, report, reset. Comment it out and the example still runs,
// with the thresholds fixed at what app_main.cpp compiles in.
#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80


// -------- pifSoundLevel ------------------------

// Level in tenths of a decibel that pifSoundLevel_ToDb() returns for silence, and that
// pifSoundLevel_FromDb() turns back into an amplitude of 0.
//#define PIF_SOUND_LEVEL_DB_MIN			(-1200)


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


#endif  // PIF_CONF_H
