/**
 * @file sd_diskio.c
 * @brief What FatFs asks of the medium it sits on, answered with the pifSd_ functions.
 *
 * This is the whole join between a file system and pif: FatFs wants sectors, pif_sd gives sectors. Nothing
 * here knows which bus the card is on, so the same file serves an SD_BUS_SPI build over pif_sd_spi and an
 * SD_BUS_SDIO build over pif_sd_sdio without a line of difference. It is also the same file as the one in
 * the Arduino Due example, which is the point of pif_sd having a bus-independent face.
 *
 * Every call holds the CPU while the card works, which is what the pifSd_ functions say they do, so f_read()
 * and f_write() hold it too. FatFs itself is told about that in ffconf.h: one task uses the card.
 */
#include "app_port.h"
#include "board_sd.h"

#include "diskio.h"
#include "ff.h"


static PifSd *_card(void)
{
	return boardSdGetCard();
}

/** Whether a started card is there. */
static BOOL _ready(void)
{
	PifSd *p_card = _card();

	return p_card && p_card->_type != PIF_SDT_NONE;
}


/* ---- what diskio.h asks for ---- */

DSTATUS disk_status(BYTE pdrv)
{
	if (pdrv) return STA_NOINIT;
	return _ready() ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
	PifSd *p_card;

	if (pdrv) return STA_NOINIT;
	if (_ready()) return 0;
	p_card = _card();
	/* pifSd_Start() wakes the card and finds what it is. It also picks a card that was put in later up. */
	if (!p_card || !pifSd_Start(p_card)) return STA_NOINIT;
	return 0;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, DWORD sector, UINT count)
{
	if (pdrv || !count) return RES_PARERR;
	if (!_ready()) return RES_NOTRDY;
	return pifSd_Read(_card(), sector, buff, count) ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, DWORD sector, UINT count)
{
	if (pdrv || !count) return RES_PARERR;
	if (!_ready()) return RES_NOTRDY;
	return pifSd_Write(_card(), sector, buff, count) ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
	if (pdrv) return RES_PARERR;
	if (!_ready()) return RES_NOTRDY;
	switch (cmd) {
	case CTRL_SYNC:			return RES_OK;		/* pifSd_Write() has finished storing when it returns */
	case GET_SECTOR_COUNT:	*(DWORD *)buff = _card()->_sectors; return RES_OK;
	case GET_SECTOR_SIZE:	*(WORD *)buff = PIF_SD_SECTOR_SIZE; return RES_OK;
	case GET_BLOCK_SIZE:	*(DWORD *)buff = 1; return RES_OK;		/* erase block unknown */
	default:				return RES_PARERR;
	}
}

/**
 * @fn get_fattime
 * @brief What FatFs stamps on a file it writes: the clock pif keeps, which the "date" command sets. A board
 *        nobody has told the time reads 2000-01-01 00:00, and so do its files.
 *
 * FAT holds local time in a directory entry, with no offset of its own, so the clock goes in as it is.
 * Bits: year - 1980 in 31..25, month in 24..21, day in 20..16, hour in 15..11, minute in 10..5,
 * second / 2 in 4..0 (FatFs ff.c GET_FATTIME).
 */
DWORD get_fattime(void)
{
	/* pif_sigTimer1ms() keeps the clock, so it is volatile and read in one go: a date stamp is not worth a
	 * critical section. */
	PifDateTime now = pif_datetime;

	return ((DWORD)(now.year + 2000 - 1980) << 25) | ((DWORD)now.month << 21) | ((DWORD)now.day << 16) |
			((DWORD)now.hour << 11) | ((DWORD)now.minute << 5) | ((DWORD)now.second >> 1);
}

#if _USE_LFN != 0
/**
 * @fn ff_convert
 * @brief The code page conversion long names need. Upstream answers this from option/ccsbcs.c, which carries
 *        the table of a code page and the upper-case table of Unicode. Neither is here, and below 0x80 a code
 *        page and Unicode agree, so the ASCII range is all that is converted.
 *
 * A file somebody put on the card under a name holding a byte above 0x7F reads back as its 8.3 alias, which
 * FatFs falls back to when a long name will not convert. It only makes "ls" less pretty.
 */
WCHAR ff_convert(WCHAR chr, UINT dir)
{
	(void)dir;		/* below 0x80 the conversion is the same in both directions */
	return chr < 0x80 ? chr : 0;
}

WCHAR ff_wtoupper(WCHAR chr)
{
	return chr >= 'a' && chr <= 'z' ? (WCHAR)(chr - ('a' - 'A')) : chr;
}
#endif
