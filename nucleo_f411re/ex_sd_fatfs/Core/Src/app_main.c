#include "app_port.h"
#include "board_sd.h"

#include "ff.h"
#include "storage/pif_fatfs.h"

#include <stdlib.h>
#include <string.h>


#define TEST_DEFAULT_KB			32		/**< How much "test" writes when no size is given */
#define TEST_CHUNK				4096	/**< Bytes of one f_write, as a logger would buffer them */
#define TEST_LINE				32		/**< Bytes of one text line of the test file */
#define TEST_FILE				"FATTEST.TXT"
#define CAT_LINES				64		/**< Lines of one "cat", as many as the log buffer carries */


PifTimerManager g_timer_1ms;

PifTimer* g_timer_led;

static PifSd *s_p_card;
static FATFS s_fs;
static BOOL s_mounted;
static uint8_t s_chunk[TEST_CHUNK];


static int _CmdMount(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdLs(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdCat(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdWrite(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdRm(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdFree(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdMkfs(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdTest(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

const PifLogCmdEntry c_psCmdTable[] = {
		{ "help", pifLog_CmdHelp, "This command", NULL, NULL },
		{ "version", pifLog_CmdPrintVersion, "Print version", NULL, NULL },
		{ "task", pifLog_CmdPrintTask, "Print task", NULL, NULL },
		{ "status", pifLog_CmdSetStatus, "Set and print status", NULL, NULL },
		{ "mount", _CmdMount, "Card and file system", NULL, NULL },
		{ "ls", _CmdLs, "List a directory", "[path]", NULL },
		{ "cat", _CmdCat, "Print a text file", "<file>", NULL },
		{ "write", _CmdWrite, "Append a line to a file", "<file> [text]", NULL },
		{ "rm", _CmdRm, "Delete a file", "<file>", NULL },
		{ "free", _CmdFree, "Free space", NULL, NULL },
		{ "mkfs", _CmdMkfs, "Format the card, erasing it", "yes", NULL },
		{ "test", _CmdTest, "Write a file and read it back", "[KB]", NULL },
		/* The clock pif keeps is what get_fattime() stamps on a file, and pif_log has the command for it. */
		{ "date", pifLog_CmdDate, "Date and time", "[<yyyy/mm/dd> [hh:mm[:ss]]]", NULL },

		{ NULL, NULL, NULL, NULL, NULL }
};


/* ---- helpers ---- */

/** Text of a FatFs FRESULT, in the order of ff.h. */
static const char *_resultText(FRESULT r)
{
	static const char *const c_text[] = { "ok", "disk error", "internal error", "card not ready", "no file",
			"no path", "invalid name", "denied (full?)", "exists", "invalid object", "write protected",
			"invalid drive", "not enabled", "no FAT file system (try: mkfs yes)", "mkfs aborted", "timeout",
			"locked", "not enough core", "too many open files", "invalid parameter" };

	return (unsigned)r < sizeof(c_text) / sizeof(c_text[0]) ? c_text[r] : "?";
}

static const char *_busText(void)
{
	if (s_p_card->_bus == PIF_SDB_SPI) return "SPI";
	return s_p_card->_bus_width == 4 ? "SDIO, 4 lines" : "SDIO, 1 line";
}

/**
 * @fn _printCardFail
 * @brief What the card last said no to, which is the one thing FatFs cannot tell: every medium trouble
 *        reaches it as the single FR_DISK_ERR. pif_sd keeps the step and what the card answered there.
 *
 * The answer means different things on the two buses, so it is read differently here. pif_sd_spi puts the R1
 * byte in _fail_resp, or the data response of a sector the card would not take; pif_sd_sdio puts the card
 * status word of the SD specification there.
 */
static void _printCardFail(void)
{
	static const char *const c_step[PIF_SDS_COUNT] = { "none", "CMD0", "CMD8", "ACMD41", "CMD58", "CMD2",
			"CMD3", "CSD read", "CMD7", "CMD16", "read", "write" };
	PifSdStep step = s_p_card->_fail_step;
	uint32_t resp = s_p_card->_fail_resp;
	const char *p_step = step < PIF_SDS_COUNT ? c_step[step] : "?";
	const char *p_note = "";

	if (s_p_card->_bus == PIF_SDB_SPI) {
		switch (step) {
		case PIF_SDS_CMD0:
			/* pif_sd_spi keeps these two apart on purpose: one is nothing there, the other is a card that is
			 * there and stuck, and clocking a stuck card does not free it. Only its power does. */
			if (resp == 0xFF) p_note = ": nothing answered, so no card or no wiring";
			else if (resp == 0xFE) p_note = ": the card holds the line busy. Power it off and on";
			break;
		case PIF_SDS_ACMD41:
			p_note = resp == 0x01 ? ": the card is there but has not finished powering up" : ": refused";
			break;
		case PIF_SDS_WRITE:
			/* The data response of the sector, which _sendData() of pif_sd_spi hands over. */
			if ((resp & 0x1F) == 0x0B) p_note = ": the sector did not arrive whole, so the clock or the wiring";
			else if ((resp & 0x1F) == 0x0D) p_note = ": the card will not store it. Is the adapter locked?";
			else if (resp == 0xFF || !resp) p_note = ": no answer to the sector";
			break;
		default:
			break;
		}
		pifLog_Printf(LT_INFO, "  card: %s answered %02lX%s (pif_error=%d)", p_step, (unsigned long)resp,
				p_note, pif_error);
		return;
	}

	/* At ACMD41 the answer is the OCR, not a card status, and pif_sd_sdio parts the two causes by the error:
	 * nothing answered against a card that answered but never reported itself powered up. */
	if (step == PIF_SDS_ACMD41) {
		p_note = pif_error == E_CANNOT_FOUND ? ": nothing answered it, so the bus is not carrying the reply"
				: ": the card answered but never reported itself powered up";
		pifLog_Printf(LT_INFO, "  card: %s, OCR %08lX%s (pif_error=%d)", p_step, (unsigned long)resp, p_note,
				pif_error);
		return;
	}

	/* The error bits of the card status, in the order the specification puts them. */
	if (resp & (1UL << 31)) p_note = ": the address is out of range";
	else if (resp & (1UL << 26)) p_note = ": write protect violation. Is the adapter locked?";
	else if (resp & (1UL << 25)) p_note = ": the card is locked";
	else if (resp & (1UL << 23)) p_note = ": the command CRC did not check out, so the clock or the wiring";
	else if (resp & (1UL << 22)) p_note = ": the card calls the command illegal";
	else if (resp & (1UL << 21)) p_note = ": the card could not correct the data it read";
	else if (resp & (1UL << 19)) p_note = ": the card reports an error of its own";
	pifLog_Printf(LT_INFO, "  card: %s, status %08lX%s (pif_error=%d)", p_step, (unsigned long)resp, p_note,
			pif_error);
}

/**
 * @fn _printResult
 * @brief How a file system call went, with what the card said when the medium is what gave way. FR_DISK_ERR
 *        on its own says no more than "the card", so it is never printed alone.
 */
static void _printResult(const char *p_what, FRESULT r)
{
	pifLog_Printf(LT_INFO, "%s: %s", p_what, _resultText(r));
	if (r == FR_DISK_ERR || r == FR_NOT_READY) _printCardFail();
}

/** Mounts the card if it is not mounted. FatFs calls disk_initialize(), which starts the card. */
static FRESULT _mount(void)
{
	FRESULT r;

	if (s_mounted && s_p_card->_type != PIF_SDT_NONE) return FR_OK;
	s_mounted = FALSE;
	r = f_mount(&s_fs, "", 1);
	s_mounted = r == FR_OK;
	return r;
}

/** Mounts and prints why if it will not. TRUE when the file system is there. */
static BOOL _ready(void)
{
	FRESULT r = _mount();

	if (r == FR_OK) return TRUE;
	_printResult("mount", r);
	return FALSE;
}

static uint32_t _freeKb(void)
{
	FATFS *p_fs;
	DWORD clusters;

	if (!s_mounted || f_getfree("", &clusters, &p_fs) != FR_OK) return 0;
	return clusters * p_fs->csize / 2;
}


/* ---- commands ---- */

static int _CmdMount(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	static const char *const c_type[] = { "none", "SDSC v1", "SDSC v2", "SDHC/SDXC" };
	static const char *const c_fat[] = { "?", "FAT12", "FAT16", "FAT32", "exFAT" };

	(void)argc;
	(void)argv;
	(void)p_entry;

	if (s_mounted) f_mount(NULL, "", 0);		/* the card may have been changed */
	s_mounted = FALSE;
	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;

	pifLog_Printf(LT_INFO, "card: %s on %s, %lu sectors (%lu MB)", c_type[s_p_card->_type % 4], _busText(),
			(unsigned long)s_p_card->_sectors, (unsigned long)(s_p_card->_sectors / 2048));
	pifLog_Printf(LT_INFO, "fs:   %s, cluster %u KB, free %lu MB", c_fat[s_fs.fs_type % 5], s_fs.csize / 2,
			(unsigned long)(_freeKb() / 1024));
	return PIF_LOG_CMD_NO_ERROR;
}

/**
 * @fn _attrText
 * @brief The attribute flags of an entry as a fixed five characters, in the spirit of the first column of
 *        ls -l. FAT has no permissions, so what is there is what FAT keeps: directory, read only, hidden,
 *        system, archive.
 */
static const char *_attrText(BYTE attrib)
{
	static char text[6];

	text[0] = (attrib & AM_DIR) ? 'd' : '-';
	text[1] = (attrib & AM_RDO) ? 'r' : '-';
	text[2] = (attrib & AM_HID) ? 'h' : '-';
	text[3] = (attrib & AM_SYS) ? 's' : '-';
	text[4] = (attrib & AM_ARC) ? 'a' : '-';
	text[5] = 0;
	return text;
}

static int _CmdLs(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	DIR dir;
	FILINFO info;
	const char *p_path = argc > 0 ? argv[0] : "/";
	FRESULT r;
	int n = 0;

	(void)p_entry;

	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	r = f_opendir(&dir, p_path);
	if (r != FR_OK) {
		_printResult("ls", r);
		return PIF_LOG_CMD_NO_ERROR;
	}
	while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
		/* The name goes last, as ls and dir put it, so that a long one cannot push the columns about. The
		 * date is what get_fattime() stamped when the file was written. */
		pifLog_Printf(LT_NONE, "  %s %8lu  %04u-%02u-%02u %02u:%02u  %s\n", _attrText(info.fattrib),
				(unsigned long)info.fsize, 1980 + (info.fdate >> 9), (info.fdate >> 5) & 0x0F,
				info.fdate & 0x1F, info.ftime >> 11, (info.ftime >> 5) & 0x3F, info.fname);
		n++;
	}
	f_closedir(&dir);
	pifLog_Printf(LT_INFO, "%d entries, free %lu MB", n, (unsigned long)(_freeKb() / 1024));
	return PIF_LOG_CMD_NO_ERROR;
}

static int _CmdCat(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	FIL file;
	FRESULT r;
	uint32_t dropped;
	int n = 0;

	(void)p_entry;

	if (argc < 1) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	r = f_open(&file, argv[0], FA_READ);
	if (r != FR_OK) {
		_printResult("cat", r);
		return PIF_LOG_CMD_NO_ERROR;
	}
	/* The whole command runs in one turn of the log task, so nothing empties the log buffer while these lines
	 * go into it. What does not fit is lost, and pif counts it, so the count is read before and after: a
	 * listing short of lines then says so rather than passing for a shorter file. */
	dropped = pifLog_DropCount();
	/* f_gets comes from _USE_STRFUNC. It keeps the newline, so the line goes out as it is. */
	while (f_gets((char *)s_chunk, 128, &file)) {
		pifLog_Printf(LT_NONE, "%s", (char *)s_chunk);
		if (++n >= CAT_LINES) break;
	}
	f_close(&file);
	pifLog_Print(LT_NONE, "\n");
	dropped = pifLog_DropCount() - dropped;
	if (n >= CAT_LINES) pifLog_Printf(LT_INFO, "cat: stopped after %d lines", CAT_LINES);
	if (dropped) pifLog_Printf(LT_INFO, "cat: %lu lines lost on the way out, the log buffer is too small",
			(unsigned long)dropped);
	return PIF_LOG_CMD_NO_ERROR;
}

static int _CmdWrite(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	FIL file;
	FRESULT r;
	uint32_t size;
	int i;

	(void)p_entry;

	if (argc < 1) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	/* FA_OPEN_APPEND makes the file if it is not there and seeks to its end if it is. */
	r = f_open(&file, argv[0], FA_WRITE | FA_OPEN_APPEND);
	if (r != FR_OK) {
		_printResult("write", r);
		return PIF_LOG_CMD_NO_ERROR;
	}
	if (argc > 1) {
		for (i = 1; i < argc; i++) f_printf(&file, i > 1 ? " %s" : "%s", argv[i]);
	}
	else f_printf(&file, "line at %02u:%02u:%02u", pif_datetime.hour, pif_datetime.minute,
			pif_datetime.second);
	f_printf(&file, "\n");
	size = f_size(&file);
	r = f_close(&file);
	if (r != FR_OK) {
		_printResult("write", r);
		return PIF_LOG_CMD_NO_ERROR;
	}
	/* The size comes along because the line goes to the end of the file: on a long one "cat" shows the head,
	 * where a line just appended is nowhere in sight, and nothing looks to have happened. */
	pifLog_Printf(LT_INFO, "write: ok, %s is now %lu bytes", argv[0], (unsigned long)size);
	return PIF_LOG_CMD_NO_ERROR;
}

static int _CmdRm(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	if (argc < 1) return PIF_LOG_CMD_TOO_FEW_ARGS;
	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	_printResult("rm", f_unlink(argv[0]));
	return PIF_LOG_CMD_NO_ERROR;
}

static int _CmdFree(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)argc;
	(void)argv;
	(void)p_entry;

	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	pifLog_Printf(LT_INFO, "free %lu KB of %lu KB", (unsigned long)_freeKb(),
			(unsigned long)((uint64_t)(s_fs.n_fatent - 2) * s_fs.csize / 2));
	return PIF_LOG_CMD_NO_ERROR;
}

static int _CmdMkfs(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	FRESULT r;

	(void)p_entry;

	/* Everything on the card goes, so it takes a word before it does anything. */
	if (argc < 1 || strcmp(argv[0], "yes")) {
		pifLog_Print(LT_INFO, "mkfs: this erases the card. Type: mkfs yes");
		return PIF_LOG_CMD_NO_ERROR;
	}
	if (s_mounted) f_mount(NULL, "", 0);
	s_mounted = FALSE;
	if (!s_p_card || (s_p_card->_type == PIF_SDT_NONE && !pifSd_Start(s_p_card))) {
		pifLog_Print(LT_INFO, "mkfs: no card");
		if (s_p_card) _printCardFail();
		return PIF_LOG_CMD_NO_ERROR;
	}
	pifLog_Print(LT_INFO, "mkfs: working, this takes a while");
	/* The work buffer has to be at least one sector. s_chunk is bigger, which lets f_mkfs work in fewer
	 * passes. */
	r = f_mkfs("", FM_FAT32, 0, s_chunk, sizeof(s_chunk));
	_printResult("mkfs", r);
	if (r == FR_OK) _CmdMount(0, NULL, NULL);
	return PIF_LOG_CMD_NO_ERROR;
}

/** Text lines a PC can open: "00001 pif-example fatfs......" and CR LF, TEST_LINE bytes each. */
static void _testLine(uint32_t line, uint8_t *p)
{
	uint32_t i;

	for (i = 0; i < 5; i++) {
		p[4 - i] = (uint8_t)('0' + line % 10);
		line /= 10;
	}
	memcpy(p + 5, " pif-example fatfs", 18);
	memset(p + 23, '.', TEST_LINE - 25);
	p[TEST_LINE - 2] = '\r';
	p[TEST_LINE - 1] = '\n';
}

static int _CmdTest(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	FIL file;
	UINT n;
	uint32_t size, pos, i, t, t_write, t_read, t_chunk_max = 0;
	uint8_t line[TEST_LINE];
	FRESULT r;

	(void)p_entry;

	if (!_ready()) return PIF_LOG_CMD_NO_ERROR;
	size = (argc > 0 ? strtoul(argv[0], NULL, 0) : TEST_DEFAULT_KB) * 1024UL;
	if (!size || size % TEST_CHUNK) {
		pifLog_Printf(LT_INFO, "test: KB has to be a multiple of %d", TEST_CHUNK / 1024);
		return PIF_LOG_CMD_INVALID_ARG;
	}

	r = f_open(&file, TEST_FILE, FA_WRITE | FA_CREATE_ALWAYS);
	if (r != FR_OK) {
		_printResult("test: open " TEST_FILE, r);
		return PIF_LOG_CMD_NO_ERROR;
	}
	/* TEST_CHUNK at a time, as a logger would write its buffer: FatFs hands whole sectors straight to the
	 * card, so a chunk of this size becomes one run of sector writes. */
	t_write = (*pif_act_timer1us)();
	for (pos = 0; r == FR_OK && pos < size; pos += TEST_CHUNK) {
		for (i = 0; i < TEST_CHUNK; i += TEST_LINE) _testLine((pos + i) / TEST_LINE, s_chunk + i);
		t = (*pif_act_timer1us)();
		r = f_write(&file, s_chunk, TEST_CHUNK, &n);
		t = (*pif_act_timer1us)() - t;
		if (t > t_chunk_max) t_chunk_max = t;
		if (r == FR_OK && n != TEST_CHUNK) r = FR_DENIED;
	}
	if (r == FR_OK) r = f_close(&file);
	t_write = (*pif_act_timer1us)() - t_write;
	if (r != FR_OK) {
		_printResult("test: write " TEST_FILE, r);
		return PIF_LOG_CMD_NO_ERROR;
	}

	r = f_open(&file, TEST_FILE, FA_READ);
	t_read = (*pif_act_timer1us)();
	for (pos = 0; r == FR_OK && pos < size; pos += TEST_CHUNK) {
		r = f_read(&file, s_chunk, TEST_CHUNK, &n);
		if (r != FR_OK) break;
		if (n != TEST_CHUNK) { r = FR_INT_ERR; break; }
		for (i = 0; i < TEST_CHUNK; i += TEST_LINE) {
			_testLine((pos + i) / TEST_LINE, line);
			if (memcmp(s_chunk + i, line, TEST_LINE)) {
				f_close(&file);
				pifLog_Printf(LT_INFO, "test: reads back wrong at byte %lu", (unsigned long)(pos + i));
				return PIF_LOG_CMD_NO_ERROR;
			}
		}
	}
	f_close(&file);
	t_read = (*pif_act_timer1us)() - t_read;
	if (r != FR_OK) {
		_printResult("test: read " TEST_FILE, r);
		return PIF_LOG_CMD_NO_ERROR;
	}

	pifLog_Printf(LT_INFO, "test: %s, %lu KB", TEST_FILE, (unsigned long)(size / 1024));
	pifLog_Printf(LT_INFO, "  written in %lums (%lu KB/s), read back in %lums (%lu KB/s)",
			(unsigned long)(t_write / 1000), (unsigned long)(t_write ? size * 1000UL / t_write : 0),
			(unsigned long)(t_read / 1000), (unsigned long)(t_read ? size * 1000UL / t_read : 0));
	pifLog_Printf(LT_INFO, "  %d bytes a write, longest %luus", TEST_CHUNK, (unsigned long)t_chunk_max);
	return PIF_LOG_CMD_NO_ERROR;
}

BOOL appSetup()
{
	s_p_card = boardSdGetCard();
	pifFatfs_AttachSd(0, s_p_card);									/* drive 0 is this card */

	if (!pifLog_UseCommand(32, c_psCmdTable, "\nSD> ")) return FALSE;	/* 32bytes */

	pifTimer_Start(g_timer_led, 500);									/* 500ms */

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***           ex_sd_fatfs            ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");

	if (!s_p_card) {
		pifLog_Print(LT_INFO, "The SD bus could not be set up");
		return FALSE;
	}
	pifLog_Printf(LT_INFO, "FatFs R0.12c on %s. Type help.",
			SD_BUS == SD_BUS_SPI ? "pif_sd_spi (SPI2)" : "pif_sd_sdio (SDIO)");
	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
	return TRUE;
}
