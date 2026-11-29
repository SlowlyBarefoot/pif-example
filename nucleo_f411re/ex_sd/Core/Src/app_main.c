#include "app_port.h"
#include "board_sd.h"

#include <stdlib.h>
#include <string.h>


#define SD_TEST_SECTORS			8		// Sectors of the write test, taken from the end of the card


PifTimerManager g_timer_1ms;

PifTimer* g_timer_led;

static PifSd *s_p_card;
static uint8_t s_buf[PIF_SD_SECTOR_SIZE], s_save[PIF_SD_SECTOR_SIZE];


static int _CmdSd(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

const PifLogCmdEntry c_psCmdTable[] = {
		{ "help", pifLog_CmdHelp, "This command", NULL },
		{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
		{ "task", pifLog_CmdPrintTask, "Print task", NULL },
		{ "status", pifLog_CmdSetStatus, "Set and print status", NULL },
		{ "sd", _CmdSd, "SD card: sd | sd read [sector] | sd test", NULL },

		{ NULL, NULL, NULL, NULL }
};


// Why the start-up stopped, by the step pif_sd kept. Which steps a bus uses differs, so a card on SPI never
// reports CMD2, CMD3 or CMD7 and one on the SDIO never reports CMD58.
//
// At ACMD41 the step on its own is not enough, and the difference matters: E_CANNOT_FOUND means nothing ever
// answered it, which is a bus that is not carrying the card's reply, while E_TIMEOUT means the card did
// answer but never reported itself powered up, which is a slow or tired card. Those call for looking in
// different places.
static const char *_stepText(PifSdStep step)
{
	static const char *const c_text[PIF_SDS_COUNT] = { "", "no answer to CMD0", "CMD8 failed",
			"card did not become ready (ACMD41)", "CMD58 failed", "CMD2 failed", "CMD3 failed",
			"CSD read failed", "CMD7 failed", "CMD16 failed", "read failed", "write failed" };

	if (step == PIF_SDS_ACMD41 && pif_error == E_CANNOT_FOUND) return "nothing answered ACMD41";
	return step < PIF_SDS_COUNT ? c_text[step] : "?";
}

static const char *_busText(PifSd *p_card)
{
	if (p_card->_bus == PIF_SDB_SPI) return "SPI";
	return p_card->_bus_width == 4 ? "SDIO, 4 lines" : "SDIO, 1 line";
}

static const char *_typeText(PifSd *p_card)
{
	static const char *const c_text[] = { "none", "SDSC v1", "SDSC v2", "SDHC/SDXC" };

	return c_text[p_card->_type % 4];
}

/**
 * Why the card said no, with what it answered at that step. The step alone is often not enough and the answer
 * is what parts the causes, so the two are never printed apart.
 *
 * What the answer means depends on the step. At ACMD41 it is the OCR: 0x00FF8000 is a card that is answering
 * and still not reporting itself powered up, while 0x00000000 means the last attempt got no answer at all,
 * since pif_sd_sdio clears it before each try. At a read or a write it is the card status.
 */
static void _printFail(const char *p_what)
{
	pifLog_Printf(LT_INFO, "sd: %s, %s (E=%d, answer %08lX)", p_what, _stepText(s_p_card->_fail_step),
			pif_error, (unsigned long)s_p_card->_fail_resp);
	/* A transfer that failed while the card reports nothing wrong is about the lines it came over, so the
	 * bus goes with it: four lines on a board that wired one is the usual answer. */
	if (s_p_card->_type != PIF_SDT_NONE) pifLog_Printf(LT_INFO, "    bus: %s", _busText(s_p_card));
}

// Starts the card if it is not running yet, which also finds a card that has been changed.
static BOOL _ready(void)
{
	if (s_p_card->_type != PIF_SDT_NONE) return TRUE;
	if (pifSd_Start(s_p_card)) return TRUE;
	_printFail("no card");
	return FALSE;
}

static int _info(void)
{
	pifSd_Start(s_p_card);			// again, in case the card was changed
	if (s_p_card->_type == PIF_SDT_NONE) {
		_printFail("no card");
		return PIF_LOG_CMD_NO_ERROR;
	}
	pifLog_Printf(LT_INFO, "sd: %s on %s", _typeText(s_p_card), _busText(s_p_card));
	pifLog_Printf(LT_INFO, "    %lu sectors, %lu MB, OCR %08lX", (unsigned long)s_p_card->_sectors,
			(unsigned long)(s_p_card->_sectors / 2048), (unsigned long)s_p_card->_ocr);
	// A card addresses its sectors one of two ways, and nothing above pif_sd has to know which.
	pifLog_Printf(LT_INFO, "    sector 1 is at %lu", (unsigned long)pifSd_Address(s_p_card, 1));
	return PIF_LOG_CMD_NO_ERROR;
}

static int _read(uint32_t sector)
{
	uint32_t i;

	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	if (!pifSd_Read(s_p_card, sector, s_buf, 1)) {
		_printFail("read failed");
		return PIF_LOG_CMD_NO_ERROR;
	}
	for (i = 0; i < 64; i++) {
		if (!(i % 16)) pifLog_Printf(LT_NONE, "\n%03lX:", (unsigned long)i);
		pifLog_Printf(LT_NONE, " %02X", s_buf[i]);
	}
	pifLog_Printf(LT_NONE, "\n... 1FE: %02X %02X%s\n", s_buf[510], s_buf[511],
			s_buf[510] == 0x55 && s_buf[511] == 0xAA ? " (boot signature)" : "");
	return PIF_LOG_CMD_NO_ERROR;
}

// Writes a pattern over the last sectors of the card, reads it back and puts what was there before back
// again, so the card comes out of this as it went in. The end of the card is used because a file system keeps
// its own tables at the start.
static int _test(void)
{
	uint32_t sector, i, t, t_max = 0, t_sum = 0;

	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	if (s_p_card->_sectors <= SD_TEST_SECTORS) {
		pifLog_Print(LT_INFO, "sd: card too small for the write test");
		return PIF_LOG_CMD_NO_ERROR;
	}

	for (sector = s_p_card->_sectors - SD_TEST_SECTORS; sector < s_p_card->_sectors; sector++) {
		if (!pifSd_Read(s_p_card, sector, s_save, 1)) break;
		for (i = 0; i < PIF_SD_SECTOR_SIZE; i++) s_buf[i] = (uint8_t)(i ^ sector);
		t = actMicros();
		if (!pifSd_Write(s_p_card, sector, s_buf, 1)) break;
		t = actMicros() - t;
		if (t > t_max) t_max = t;
		t_sum += t;
		memset(s_buf, 0, sizeof(s_buf));
		if (!pifSd_Read(s_p_card, sector, s_buf, 1)) break;
		for (i = 0; i < PIF_SD_SECTOR_SIZE && s_buf[i] == (uint8_t)(i ^ sector); i++);
		if (!pifSd_Write(s_p_card, sector, s_save, 1)) break;		// put back what was there
		if (i < PIF_SD_SECTOR_SIZE) {
			pifLog_Printf(LT_INFO, "sd: sector %lu reads back wrong at byte %lu", (unsigned long)sector,
					(unsigned long)i);
			return PIF_LOG_CMD_NO_ERROR;
		}
	}
	if (sector < s_p_card->_sectors) {
		pifLog_Printf(LT_INFO, "sd: sector %lu failed", (unsigned long)sector);
		_printFail("the transfer");
		return PIF_LOG_CMD_NO_ERROR;
	}
	pifLog_Printf(LT_INFO, "sd: %d sectors written, read back and restored", SD_TEST_SECTORS);
	pifLog_Printf(LT_INFO, "    a sector took %luus on average, %luus at worst",
			(unsigned long)(t_sum / SD_TEST_SECTORS), (unsigned long)t_max);
	return PIF_LOG_CMD_NO_ERROR;
}

// sd                 card and what bus it is on
// sd read [sector]   the first 64 bytes of a sector and its last two
// sd test            write test on the last sectors, each restored afterwards
static int _CmdSd(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	if (!s_p_card) {
		pifLog_Print(LT_INFO, "sd: the bus could not be set up");
		return PIF_LOG_CMD_NO_ERROR;
	}
	if (argc == 0) return _info();
	if (!strcmp(argv[0], "read")) return _read(argc > 1 ? strtoul(argv[1], NULL, 0) : 0);
	if (!strcmp(argv[0], "test")) return _test();
	return PIF_LOG_CMD_INVALID_ARG;
}

BOOL appSetup()
{
	s_p_card = boardSdGetCard();

	if (!pifLog_UseCommand(32, c_psCmdTable, "\nDebug> ")) return FALSE;	// 32bytes

	pifTimer_Start(g_timer_led, 500);										// 500ms

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***              ex_sd               ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "SD bus: %s", SD_BUS == SD_BUS_SPI ? "SPI2 (pif_sd_spi)" : "SDIO (pif_sd_sdio)");
	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d\n", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
	return TRUE;
}
