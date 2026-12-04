#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL
//#define PIF_COLLECT_SIGNAL_VS1838B


// -------- pifLog -------------------------------

//#define PIF_NO_LOG
//#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


// -------- pifVs1838b ---------------------------

//#define PIF_VS1838B_CONTROL_PERIOD		20
//#define PIF_VS1838B_TOLERANCE				30
//#define PIF_VS1838B_RELEASE_TIME			150
//#define PIF_VS1838B_QUEUE_SIZE			4

// The widths of a whole frame handed to evt_raw, which is how a remote that speaks another protocol is
// read. pifVs1838b_AttachRawBuffer() takes a buffer of the application for them.
//#define PIF_USE_VS1838B_RAW

// The remote read as a source of keys for a menu, through a keymap of command to character.
//#define PIF_USE_VS1838B_KEY_HOOK


#endif  // PIF_CONF_H
