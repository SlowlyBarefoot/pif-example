#include "app_port.h"

#include <string.h>


#define RC522_DETECT_PERIOD		300		///< How often the reader looks for a card, in ms
#define RC522_DUMP_SECTOR		1		///< Sector whose data blocks are dumped when a Classic turns up
#define RC522_BLOCKS_PER_SECTOR	4


PifLed g_led_l;
PifTimerManager g_timer_1ms;

static PifRc522 *s_p_rc522;
/// The key a MIFARE Classic leaves the factory with. A card someone has already keyed does not take it.
static const uint8_t c_default_key[PIF_RC522_KEY_SIZE] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };


/**
 * @fn _hexLine
 * @brief Writes a short buffer out as hex, for one log line. The string lasts until the next call.
 */
static const char* _hexLine(const uint8_t *p_data, uint8_t size)
{
	static char s_line[3 * PIF_RC522_BLOCK_SIZE];
	uint8_t i;

	if (size > PIF_RC522_BLOCK_SIZE) size = PIF_RC522_BLOCK_SIZE;
	for (i = 0; i < size; i++) {
		s_line[i * 3] = kPifHexUpperChar[p_data[i] >> 4];
		s_line[i * 3 + 1] = kPifHexUpperChar[p_data[i] & 0x0F];
		s_line[i * 3 + 2] = ' ';
	}
	s_line[size ? size * 3 - 1 : 0] = 0;
	return s_line;
}

/**
 * @fn _dumpSector
 * @brief Opens one sector with key A and reads its data blocks.
 *
 * The authentication holds for the whole sector, so one of them covers every block of it, and the cipher
 * has to be turned off again before another card is talked to.
 */
static void _dumpSector(PifRc522 *p_owner, uint8_t sector)
{
	PifRc522Key key;
	uint8_t buffer[PIF_RC522_READ_SIZE];
	uint8_t first = (uint8_t)(sector * RC522_BLOCKS_PER_SECTOR);
	uint8_t block, size;

	memcpy(key.key, c_default_key, sizeof(key.key));
	if (!pifRc522_MifareAuthenticate(p_owner, RC522_PICC_CMD_MF_AUTH_KEY_A, first, &key, &p_owner->_uid)) {
		// A card that does not take the key says nothing at all, so this comes back as a timeout.
		pifLog_Printf(LT_WARN, "  Sector %d: key A FFFFFFFFFFFF not taken (status=%d)", sector,
				p_owner->_status);
		return;
	}

	// The last block of a sector is its trailer: the keys and the access bits, not data.
	for (block = first; block < first + RC522_BLOCKS_PER_SECTOR - 1; block++) {
		size = sizeof(buffer);
		if (!pifRc522_MifareRead(p_owner, block, buffer, &size)) {
			pifLog_Printf(LT_WARN, "  Block %2d: read failed (status=%d)", block, p_owner->_status);
			break;
		}
		pifLog_Printf(LT_INFO, "  Block %2d: %s", block, _hexLine(buffer, PIF_RC522_BLOCK_SIZE));
	}

	// Until this the cipher runs and no other card can be reached.
	pifRc522_StopCrypto1(p_owner);
}

/**
 * @fn _evtDetect
 * @brief Gets each card the detect task selects.
 *
 * The task calls this while the card is still selected, so the card can be worked with from here. It runs
 * inside the task, and whatever it does holds the CPU as the rest of the task does, so the LED stops
 * blinking while a sector is read.
 */
static void _evtDetect(PifRc522 *p_owner, PifRc522Uid *p_uid)
{
	PifRc522PiccType type = pifRc522_GetPiccType(p_uid->sak);

	pifLog_Printf(LT_INFO, "Card UID: %s", _hexLine(p_uid->uid, p_uid->size));
	pifLog_Printf(LT_INFO, "  %d bytes, SAK %02X, %s", p_uid->size, p_uid->sak,
			pifRc522_GetPiccTypeName(type));

	switch (type) {
	case RC522_PICC_TYPE_MIFARE_MINI:
	case RC522_PICC_TYPE_MIFARE_1K:
	case RC522_PICC_TYPE_MIFARE_4K:
		_dumpSector(p_owner, RC522_DUMP_SECTOR);
		break;

	default:
		// An Ultralight has no sectors and no keys, and the cards that follow ISO/IEC 14443-4 want a
		// protocol of their own, which this example does not carry.
		pifLog_Print(LT_INFO, "  No sector dump for this kind of card");
		break;
	}
}

static void _evtRemove(PifRc522 *p_owner)
{
	(void)p_owner;

	pifLog_Print(LT_INFO, "Card gone");
}

BOOL appSetup()
{
	uint8_t version;

	// The LED and the banner come first, before the reader is touched. pif_Init() calls pif_Exit() when a
	// setup fails, and that clears every task: the LED stops and the log, which only leaves through its
	// task, is never sent. A reader that does not answer would take both with it and leave nothing to read.
    if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;											// 500ms
    g_led_l._p_task->name = "LedL";
    pifLed_SBlinkOn(&g_led_l, 1 << 0);

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***             ex_rc522             ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");

	// This resets the chip and sets it up, so it holds the CPU for some tens of ms and the LED stops.
	s_p_rc522 = boardRc522Get();
	if (!s_p_rc522) {
		// Not a failure of the setup: the LED goes on blinking and the log goes on running, so this line
		// can be read and the wiring looked at.
		pifLog_Printf(LT_ERROR, "The RC522 could not be set up (error=%d). Check the wiring, the 3.3V and "
				"the SPI on the ICSP header", pif_error);
		return TRUE;
	}

	// 0x91 is an MFRC522 version 1.0 and 0x92 a version 2.0. The clones on cheap boards answer with
	// something else again, and most of them still work.
	if (pifRc522_GetVersion(s_p_rc522, &version)) {
		pifLog_Printf(LT_INFO, "RC522 on SPI, version register %02X", version);
	}

	s_p_rc522->evt_detect = _evtDetect;
	s_p_rc522->evt_remove = _evtRemove;
	if (!pifRc522_StartDetect(s_p_rc522, RC522_DETECT_PERIOD)) return FALSE;
	pifLog_Printf(LT_INFO, "Looking for a card every %dms", RC522_DETECT_PERIOD);

	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
    return TRUE;
}
