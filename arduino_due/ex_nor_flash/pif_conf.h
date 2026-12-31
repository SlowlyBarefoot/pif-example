#ifndef PIF_CONF_H
#define PIF_CONF_H


// -------- pif Configuration --------------------

//#define PIF_DEBUG

//#define PIF_STATIC_INLINE			        static inline

//#define PIF_WEAK							__attribute__ ((weak))

#define PIF_USE_PRINTF_FLOAT


// -------- pifNorFlash --------------------------

// The clock the flash is driven at, at most. pif_nor_flash hands this to pifSpiPort_AddDevice() when it adds
// the chip, so it is the only place the clock is set -- there is no run-time setter for it.
//
// The default of pif_nor_flash is 50MHz, which is what the part takes and not what wiring does. 8MHz is
// what a W25Q64 on dupont wires carries without trouble, and the Due's divider turns it into 84/11 =
// 7.636MHz. Short, tidy wiring will do 21MHz (divider 4); a breadboard with long leads may need 4MHz
// (divider 21). The log prints what the divider actually came to.
#define PIF_NOR_FLASH_SPI_HZ				8000000UL

// Read with the fast read command (0x0B) instead of the plain one (0x03), which costs one dummy byte a frame
// and is what a clock above 50MHz needs. Nothing on a Due needs it -- the wiring gives out long before the
// plain read command does -- so it is here to be turned on against the real chip and read in the log, not for
// the speed. Above 50MHz pif_nor_flash defines it by itself, since a plain read at that clock does not fail,
// it returns wrong bytes.
#define PIF_USE_NOR_FLASH_FAST_READ

// Reach past the first 16MB through the extended address register. A W25Q64 is 8MB, so it is not wanted here;
// a W25Q256 (32MB) would be.
//#define PIF_USE_NOR_FLASH_EXTENDED_ADDRESS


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
//#define PIF_LOG_COMMAND

//#define PIF_LOG_LINE_SIZE					80


// -------- pifTask ------------------------------

//#define PIF_USE_TASK_STATISTICS


// -------- pifTimer -----------------------------

//#define PIF_PWM_MAX_DUTY					1000


#endif  // PIF_CONF_H
