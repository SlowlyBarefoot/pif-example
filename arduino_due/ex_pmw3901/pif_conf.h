#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL
//#define PIF_COLLECT_SIGNAL_SPI
//#define PIF_COLLECT_SIGNAL_PMW3901


// -------- pifLog -------------------------------

//#define PIF_NO_LOG
// The command line of the log. It is what the flow, orient and cal commands of app_main.cpp hang
// on, so this example wants it.
#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


// -------- pifPmw3901 ---------------------------

// Every wait below is the chip's own and holds the CPU. They are left at their defaults here; the
// numbers are in pif/include/sensor/flow/pif_pmw3901.h and in section 2 of the README.

// How long (ms) pifPmw3901_Init() leaves the chip after the reset before it says anything else.
//#define PIF_PMW3901_RESET_DELAY_MS		20

// Wait (us) between the address of a read and the data of it. Once per reading at run time.
//#define PIF_PMW3901_TSRAD_US				35

// How long (us) the chip select stays low after the last clock of a write.
//#define PIF_PMW3901_TSCLK_NCS_US			35

// Wait (us) after a write, and after a read, before anything else is said to the chip.
//#define PIF_PMW3901_TSWW_US				45
//#define PIF_PMW3901_TSRR_US				20

// What makes a reading worth having: fewer features than the first with the shutter at the second
// is a surface the device cannot see.
//#define PIF_PMW3901_SQUAL_MIN				0x19
//#define PIF_PMW3901_SHUTTER_UPPER_MAX		0x1F


#endif  // PIF_CONF_H
