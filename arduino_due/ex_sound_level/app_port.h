#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "sound/pif_sound_level.h"


// uart tx, uart rx, log, sound acquire, report: 5. PIF_LOG_COMMAND is what brings the last two in.
#define TASK_SIZE				7

// The timer interrupt takes one reading at this rate. 4 kHz is low for audio and high for what this
// example asks: only the energy of the sound is measured, and the HW-484 has no filter before its
// output, so whatever is above 2 kHz folds back into the band and lands in that energy all the same.
// A higher rate wants the ADC driven directly or through the DMA rather than through analogRead().
#define SOUND_RATE_HZ			4000
// 80 readings, so a level comes out every 20 ms.
#define SOUND_WINDOW			80
// A 12-bit reading sits on the bias of the amplifier, near 2048, and swings 2047 either way at full
// scale. It is what the decibels of pifSoundLevel_ToDb() are measured against.
#define SOUND_FULL_SCALE		2047


extern PifSoundLevel g_sound;


BOOL portSetup();
BOOL appSetup();

/**
 * @brief Shows the state of the sound detector on the LED of the board.
 * @param state ON or OFF.
 */
void portSoundLed(SWITCH state);

/**
 * @brief Reads DO, the comparator of the HW-484, whose threshold is the potentiometer on the board.
 * @return Level of the pin, 0 or 1. Which one means sound depends on the board.
 */
int portSoundDigital();


#endif	// APP_PORT_H
