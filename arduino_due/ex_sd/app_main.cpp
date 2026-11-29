#include "app_port.h"
#include "board_sd.h"

#include <string.h>


#define SD_TEST_SECTORS			8		///< Sectors of the write test, taken from the end of the card
#define SD_CHECK_PERIOD			2000	///< How often a slot with no card in it is looked at again, in ms


PifLed g_led_l;
PifTimerManager g_timer_1ms;

static PifSd *s_p_card;
static uint8_t s_buf[PIF_SD_SECTOR_SIZE], s_save[PIF_SD_SECTOR_SIZE];


static const char *_typeText(PifSd *p_card)
{
	static const char *const c_text[] = { "none", "SDSC v1", "SDSC v2", "SDHC/SDXC" };

	return c_text[p_card->_type % 4];
}

static void _printInfo(PifSd *p_card)
{
	pifLog_Printf(LT_INFO, "Card: %s on SPI", _typeText(p_card));
	pifLog_Printf(LT_INFO, "  %lu sectors, %lu MB, OCR %08lX", (unsigned long)p_card->_sectors,
			(unsigned long)(p_card->_sectors / 2048), (unsigned long)p_card->_ocr);
	// A card addresses its sectors one of two ways, and nothing above pif_sd has to know which.
	pifLog_Printf(LT_INFO, "  sector 1 is at %lu", (unsigned long)pifSd_Address(p_card, 1));
}

/**
 * @fn _readTest
 * @brief Reads the first sector and says whether it carries the signature a partitioned card ends it with.
 */
static void _readTest(PifSd *p_card)
{
	if (!pifSd_Read(p_card, 0, s_buf, 1)) {
		pifLog_Printf(LT_ERROR, "Sector 0 read failed: step=%d error=%d", p_card->_fail_step, pif_error);
		return;
	}
	pifLog_Printf(LT_INFO, "Sector 0: %02X %02X %02X %02X ... %02X %02X%s", s_buf[0], s_buf[1], s_buf[2],
			s_buf[3], s_buf[510], s_buf[511],
			s_buf[510] == 0x55 && s_buf[511] == 0xAA ? " (boot signature)" : "");
}

/**
 * @fn _writeTest
 * @brief Writes a pattern over the last sectors of the card, reads it back and puts what was there before
 *        back again, so the card comes out of this as it went in. The end of the card is used because a file
 *        system keeps its own tables at the start.
 */
static void _writeTest(PifSd *p_card)
{
	uint32_t sector, i, t, t_max = 0, t_sum = 0;

	if (p_card->_sectors <= SD_TEST_SECTORS) {
		pifLog_Print(LT_WARN, "Card too small for the write test");
		return;
	}

	for (sector = p_card->_sectors - SD_TEST_SECTORS; sector < p_card->_sectors; sector++) {
		if (!pifSd_Read(p_card, sector, s_save, 1)) break;
		for (i = 0; i < PIF_SD_SECTOR_SIZE; i++) s_buf[i] = (uint8_t)(i ^ sector);
		t = (*pif_act_timer1us)();
		if (!pifSd_Write(p_card, sector, s_buf, 1)) break;
		t = (*pif_act_timer1us)() - t;
		if (t > t_max) t_max = t;
		t_sum += t;
		memset(s_buf, 0, sizeof(s_buf));
		if (!pifSd_Read(p_card, sector, s_buf, 1)) break;
		for (i = 0; i < PIF_SD_SECTOR_SIZE && s_buf[i] == (uint8_t)(i ^ sector); i++);
		if (!pifSd_Write(p_card, sector, s_save, 1)) break;		// put back what was there
		if (i < PIF_SD_SECTOR_SIZE) {
			pifLog_Printf(LT_ERROR, "Sector %lu reads back wrong at byte %lu", (unsigned long)sector,
					(unsigned long)i);
			return;
		}
	}
	if (sector < p_card->_sectors) {
		pifLog_Printf(LT_ERROR, "Sector %lu failed: step=%d error=%d", (unsigned long)sector,
				p_card->_fail_step, pif_error);
		return;
	}
	pifLog_Printf(LT_INFO, "Write test: %d sectors written, read back and restored", SD_TEST_SECTORS);
	pifLog_Printf(LT_INFO, "  a sector took %luus on average, %luus at worst",
			(unsigned long)(t_sum / SD_TEST_SECTORS), (unsigned long)t_max);
}

/**
 * @fn _taskCard
 * @brief Starts a card that is not running yet and tries it out. Once one is running this does nothing, so a
 *        card put in later is picked up and the same card is not tested over and over.
 *
 * The card holds the CPU while it works, up to a second in pifSd_Start() and sometimes over 100ms in a write,
 * and a pif task runs to its end before the next one gets a turn. So the LED stops blinking while this runs,
 * which is what a card on either bus costs and the reason the pifSd_ functions say not to call them from a
 * loop with a deadline.
 */
static uint32_t _taskCard(PifTask *p_task)
{
	(void)p_task;

	if (s_p_card->_type != PIF_SDT_NONE) return 0;

	if (!pifSd_Start(s_p_card)) {
		pifLog_Printf(LT_WARN, "No card: step=%d error=%d", s_p_card->_fail_step, pif_error);
		return 0;
	}
	_printInfo(s_p_card);
	_readTest(s_p_card);
	_writeTest(s_p_card);
	return 0;
}

BOOL appSetup()
{
	s_p_card = boardSdGetCard();

    if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;											// 500ms
    g_led_l._p_task->name = "LedL";
    pifLed_SBlinkOn(&g_led_l, 1 << 0);

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***              ex_sd               ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");

	if (!s_p_card) {
		pifLog_Print(LT_ERROR, "The SD bus could not be set up");
		return FALSE;
	}
	pifLog_Print(LT_INFO, "SD bus: SPI (pif_sd_spi)");
	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, SD_CHECK_PERIOD * 1000, _taskCard, NULL, TRUE))
		return FALSE;

	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
    return TRUE;
}
