#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))

//#define PIF_USE_PRINTF_FLOAT


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL


// -------- pifKeypad ----------------------------

//#define PIF_KEYPAD_DEFAULT_HOLD_TIME		100
//#define PIF_KEYPAD_DEFAULT_LONG_TIME		1000
//#define PIF_KEYPAD_DEFAULT_DOUBLE_TIME	300


// -------- pifLog -------------------------------

//#define PIF_NO_LOG
//#define PIF_LOG_COMMAND

// A block dump is 16 bytes of hex, which does not fit in the 80 bytes a line holds by default.
#define PIF_LOG_LINE_SIZE					96


// -------- pifRc522 -----------------------------

//#define PIF_RC522_COMM_TIMEOUT_MS			40
//#define PIF_RC522_CRC_TIMEOUT_MS			10


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


// -------- pifTimer -----------------------------

//#define PIF_PWM_MAX_DUTY					1000


#endif  // PIF_CONF_H
