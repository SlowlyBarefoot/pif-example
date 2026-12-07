#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "core/pif_timer_manager.h"
#include "sound/pif_sound_tone.h"


// uart rx, uart tx, log, tone acquire, report: 5. The one left over is for whatever is added here.
#define TASK_SIZE				6
#define TIMER_1MS_SIZE			1

// TIM3 ticks at this rate and one ADC reading goes into the sliding DFT at every tick.
#define TONE_RATE_HZ			8000
// Samples the DFT covers: 32 ms of sound, with the bins 8000 / 256 = 31.25 Hz apart. The resolution
// and the delay are the same number, so a narrower bin is also a slower answer.
#define TONE_WINDOW				256
// The band that is searched at startup. 700 to 1500 Hz covers a whistle and most of what a tone
// generator on a phone is set to. It is deliberately wider than one tone: the bins outside the peak
// are what the noise floor is measured from, and a band of three or four bins leaves nothing to
// measure it with. The `band` command of the terminal changes it.
#define TONE_MIN_HZ				700.0f
#define TONE_MAX_HZ				1500.0f
// Bins the buffer holds, which is the widest band `band` will take: about 2.2 kHz, or 0 to 2000 Hz.
// The startup band takes 29 of them. Every bin the band uses is updated on every sample, so a full
// buffer is also about two and a half times the work of the startup band.
#define TONE_BIN_CAPACITY		72

#define SOUND_AO_PIN			"A0 (PA0)"


// The window and the bins of the sliding DFT. They are not private to the port because the `band`
// command makes the instance again over the same buffers.
extern float g_tone_samples[TONE_WINDOW];
extern PifSdftBin g_tone_bins[TONE_BIN_CAPACITY];

extern PifSoundTone g_tone;
extern PifTimerManager g_timer_1ms;


uint32_t actMicros();
BOOL portSetup();
BOOL appSetup();

/**
 * @brief Shows the state of the tone detector on LD2.
 * @param state ON or OFF.
 */
void portToneLed(SWITCH state);

/**
 * @brief Turns the 8 kHz sampling interrupt on or off. OFF leaves nothing that can touch g_tone,
 *        which is what makes it safe to build it again from a task.
 * @param state ON or OFF.
 */
void portToneSampling(SWITCH state);


#endif	// APP_PORT_H
