#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))


// -------- pifCollectSignal ---------------------

//#define PIF_COLLECT_SIGNAL
//#define PIF_COLLECT_SIGNAL_I2C
//#define PIF_COLLECT_SIGNAL_VL53L1X


// -------- pifLog -------------------------------

//#define PIF_NO_LOG
// The command line of the log. It is what the tof, roi, window, filter and cal commands of
// app_main.cpp hang on, so this example wants it.
#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


// -------- pifVl53l1x ---------------------------

// How long (ms) pifVl53l1x_Init() waits for the firmware of the device to boot, which takes 1.2ms
// after the supply is up. portSetup() already leaves it that long after letting XSHUT go, so the
// default is only a safety net here.
//#define PIF_VL53L1X_BOOT_TIMEOUT_MS		50

// How long (ms) pifVl53l1x_Init() waits for the one measurement that calibrates the part, which
// runs with the timing budget of the configuration block, about 100ms.
//#define PIF_VL53L1X_CALIBRATION_TIMEOUT_MS	500


#endif  // PIF_CONF_H
