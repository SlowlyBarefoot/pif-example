#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL
//#define PIF_COLLECT_SIGNAL_SOUND_TONE


// -------- pifLog -------------------------------

//#define PIF_NO_LOG

// The command line of the log, on the same serial port the report goes out on. app_main.c builds a
// table on it: band, hop, detect, tone, level, report, reset. Comment it out and the example still
// runs, with the band and the detection fixed at what app_main.c compiles in.
#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80


// -------- pifSoundTone -------------------------

// Damping of the sliding DFT, above 0 and at most 1. Slightly below 1 keeps float rounding from
// building up; 1 is the exact DFT.
//#define PIF_SOUND_TONE_DAMPING			0.9999f


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


#endif  // PIF_CONF_H
