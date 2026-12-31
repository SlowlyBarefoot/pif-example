#include "app_port.h"

#include <string.h>


/// Bytes of the pattern written and read back. Crosses a page boundary on purpose: a program may not run past
/// the end of its 256 byte page, and pifNorFlash_Program() is what cuts it there.
#define PATTERN_SIZE			600
/// Where in the test sector the pattern starts, so that it begins in the middle of a page as well as ending in
/// one. 200 + 600 is 56, 256, 256 and 32 bytes: four programs out of one call.
#define PATTERN_OFFSET			200

/// Bytes read in one go when the read speed is measured. A multiple of the sector, so the read crosses pages
/// and sectors and the chip steps its own address across both.
#define READ_BENCH_SIZE			4096

/// Longest the busy loop of the left-alone test waits before giving up, in ms. A 4KB sector is tens of
/// milliseconds and a few hundred at worst, so this is well clear of a chip that is merely slow.
#define POLL_LIMIT_MS			1000

/// How often a bus with nothing on it is looked at again, in ms. A chip that is there is tested once.
#define RETRY_PERIOD			3000


PifLed g_led_l;
PifTimerManager g_timer_1ms;

static PifNorFlash *s_p_flash;
static uint8_t s_buf[PATTERN_SIZE];
static BOOL s_done;

/// Where the tests write: the last 64KB block of the chip. The end, because anything a chip is carrying is
/// more likely to be at the start of it -- a file system puts its tables there, and so does pif_littlefs.
static uint32_t s_test_block;


/// The pattern a byte of the test area should hold, which depends on where it is: a run of the same byte would
/// not catch an address that came out wrong.
static uint8_t _pattern(uint32_t addr)
{
	return (uint8_t)(addr * 7 + (addr >> 8));
}

/**
 * @fn _printInfo
 * @brief What answered on the bus, and what this build drives it with.
 */
static void _printInfo(PifNorFlash *p_flash)
{
	const uint8_t *p_id = p_flash->_jedec_id;

	pifLog_Printf(LT_INFO, "Flash: JEDEC %02X %02X %02X", p_id[0], p_id[1], p_id[2]);
	pifLog_Printf(LT_INFO, "  %lu KB (%lu Mbit), %lu sectors of %d, %lu blocks of %d",
			(unsigned long)(p_flash->_capacity / 1024), (unsigned long)(p_flash->_capacity / 131072),
			(unsigned long)(p_flash->_capacity / PIF_NOR_FLASH_SECTOR_SIZE), PIF_NOR_FLASH_SECTOR_SIZE,
			(unsigned long)(p_flash->_capacity / PIF_NOR_FLASH_BLOCK_SIZE), PIF_NOR_FLASH_BLOCK_SIZE);
	// The manufacturer byte is the only one of the three that is assigned rather than made up by the vendor,
	// so it is the one worth naming. 0xEF is Winbond, which is what a W25Q64 answers.
	pifLog_Printf(LT_INFO, "  maker %02X (%s), asked for %lu Hz, driven at %lu Hz", p_id[0],
			p_id[0] == 0xEF ? "Winbond" : (p_id[0] == 0xC2 ? "Macronix" :
			(p_id[0] == 0xC8 ? "GigaDevice" : (p_id[0] == 0x9D ? "ISSI" : "see JEP106"))),
			(unsigned long)PIF_NOR_FLASH_SPI_HZ, (unsigned long)boardNorFlashHz());
#ifdef PIF_USE_NOR_FLASH_FAST_READ
	pifLog_Print(LT_INFO, "  reads with the fast read command (0x0B), one dummy byte a frame");
#else
	pifLog_Print(LT_INFO, "  reads with the plain read command (0x03), good to 50MHz");
#endif
}

/**
 * @fn _eraseProgramTest
 * @brief The cycle the whole part is for: erase a sector, see it read as ones, program a pattern across page
 *        boundaries, read it back.
 * @return TRUE when every step passed.
 */
static BOOL _eraseProgramTest(PifNorFlash *p_flash)
{
	uint32_t addr = s_test_block + PATTERN_OFFSET;
	uint32_t t, i;

	t = (*pif_act_timer1us)();
	if (!pifNorFlash_EraseSector(p_flash, s_test_block)) {
		pifLog_Printf(LT_ERROR, "Sector erase failed: error=%d", pif_error);
		return FALSE;
	}
	t = (*pif_act_timer1us)() - t;
	pifLog_Printf(LT_INFO, "Sector erase (4KB): %luus", (unsigned long)t);

	// An erased byte is 0xFF, and programming only turns bits off: a sector that did not come up all ones
	// would take the pattern below as the AND of the two and the mistake would look like bad data instead.
	memset(s_buf, 0, sizeof(s_buf));
	if (!pifNorFlash_Read(p_flash, s_test_block, s_buf, sizeof(s_buf))) {
		pifLog_Printf(LT_ERROR, "Read after erase failed: error=%d", pif_error);
		return FALSE;
	}
	for (i = 0; i < sizeof(s_buf) && s_buf[i] == 0xFF; i++);
	if (i < sizeof(s_buf)) {
		pifLog_Printf(LT_ERROR, "Erased sector reads %02X at byte %lu, not FF", s_buf[i], (unsigned long)i);
		return FALSE;
	}

	for (i = 0; i < PATTERN_SIZE; i++) s_buf[i] = _pattern(addr + i);
	t = (*pif_act_timer1us)();
	if (!pifNorFlash_Program(p_flash, addr, s_buf, PATTERN_SIZE)) {
		pifLog_Printf(LT_ERROR, "Program failed: error=%d", pif_error);
		return FALSE;
	}
	t = (*pif_act_timer1us)() - t;
	// Four pages, because the run starts in the middle of one: the driver cut it at each boundary and waited
	// for each page, so this is four program times and the bytes of all of them on the bus.
	pifLog_Printf(LT_INFO, "Program %d bytes from offset %d: %luus, 4 pages", PATTERN_SIZE, PATTERN_OFFSET,
			(unsigned long)t);

	memset(s_buf, 0, sizeof(s_buf));
	if (!pifNorFlash_Read(p_flash, addr, s_buf, PATTERN_SIZE)) {
		pifLog_Printf(LT_ERROR, "Read back failed: error=%d", pif_error);
		return FALSE;
	}
	for (i = 0; i < PATTERN_SIZE && s_buf[i] == _pattern(addr + i); i++);
	if (i < PATTERN_SIZE) {
		pifLog_Printf(LT_ERROR, "Reads back wrong at byte %lu: %02X, not %02X", (unsigned long)i, s_buf[i],
				_pattern(addr + i));
		return FALSE;
	}
	pifLog_Print(LT_INFO, "  read back and verified");
	return TRUE;
}

/**
 * @fn _readBench
 * @brief How fast the chip is read, which is the bus and nothing else: a read is one command and then bytes,
 *        with no waiting anywhere in it.
 *
 * Worth having because it is the one figure a fast read build should change and a plain read build should
 * not, and because it says what the wiring is really carrying rather than what the divider was asked for.
 */
static void _readBench(PifNorFlash *p_flash)
{
	uint32_t left = READ_BENCH_SIZE, addr = s_test_block, n;
	uint32_t t;

	t = (*pif_act_timer1us)();
	while (left) {
		n = left > sizeof(s_buf) ? sizeof(s_buf) : left;
		if (!pifNorFlash_Read(p_flash, addr, s_buf, n)) {
			pifLog_Printf(LT_ERROR, "Read bench failed at %lu: error=%d", (unsigned long)addr, pif_error);
			return;
		}
		addr += n;
		left -= n;
	}
	t = (*pif_act_timer1us)() - t;
	if (!t) t = 1;
	pifLog_Printf(LT_INFO, "Read %d bytes in %luus, %lu KB/s", READ_BENCH_SIZE, (unsigned long)t,
			(unsigned long)((uint64_t)READ_BENCH_SIZE * 1000000UL / t / 1024));
}

/**
 * @fn _markSectors
 * @brief Puts one byte at the start of every sector of the test block, so that an erase can be seen to have
 *        cleared exactly the sectors it was meant to and no others.
 */
static BOOL _markSectors(PifNorFlash *p_flash)
{
	uint32_t i, addr;
	uint8_t b;

	for (i = 0; i < PIF_NOR_FLASH_BLOCK_SIZE / PIF_NOR_FLASH_SECTOR_SIZE; i++) {
		addr = s_test_block + i * PIF_NOR_FLASH_SECTOR_SIZE;
		if (!pifNorFlash_Erase(p_flash, addr, NFU_SECTOR_4KB)) return FALSE;
		b = _pattern(addr);
		if (!pifNorFlash_Program(p_flash, addr, &b, 1)) return FALSE;
	}
	return TRUE;
}

/// How many of the test block's sectors still carry their marker, counted from the start. -1 on a read error.
static int32_t _markedSectors(PifNorFlash *p_flash, uint32_t *p_cleared)
{
	uint32_t i, addr, marked = 0, cleared = 0;
	uint8_t b;

	for (i = 0; i < PIF_NOR_FLASH_BLOCK_SIZE / PIF_NOR_FLASH_SECTOR_SIZE; i++) {
		addr = s_test_block + i * PIF_NOR_FLASH_SECTOR_SIZE;
		if (!pifNorFlash_Read(p_flash, addr, &b, 1)) return -1;
		if (b == _pattern(addr)) marked++;
		else if (b == 0xFF) cleared++;
	}
	*p_cleared = cleared;
	return (int32_t)marked;
}

/**
 * @fn _blockEraseTest
 * @brief The 32KB and 64KB erases: that each clears its own unit and nothing above it, and what each costs
 *        against the 4KB sector.
 *
 * The point of a block is the arithmetic at the end of this: a block takes a few times as long as a sector
 * but stands for eight or sixteen of them, so clearing an area is several times quicker through blocks. That
 * is the difference between a chip that can be wiped while the craft waits on the ground and one that cannot.
 */
static BOOL _blockEraseTest(PifNorFlash *p_flash)
{
	uint32_t t_sector, t_half, t_block, cleared;
	int32_t marked;

	// A 32KB block is the lower half of the test block: the eight sectors in it go, the eight above stay.
	if (!_markSectors(p_flash)) {
		pifLog_Printf(LT_ERROR, "Marking the sectors failed: error=%d", pif_error);
		return FALSE;
	}
	t_sector = (*pif_act_timer1us)();
	if (!pifNorFlash_Erase(p_flash, s_test_block + PIF_NOR_FLASH_SECTOR_SIZE, NFU_SECTOR_4KB)) {
		pifLog_Printf(LT_ERROR, "Sector erase failed: error=%d", pif_error);
		return FALSE;
	}
	t_sector = (*pif_act_timer1us)() - t_sector;
	marked = _markedSectors(p_flash, &cleared);
	if (marked != 15) {
		pifLog_Printf(LT_ERROR, "A 4KB erase left %ld sectors marked, not 15", (long)marked);
		return FALSE;
	}

	if (!_markSectors(p_flash)) {
		pifLog_Printf(LT_ERROR, "Marking the sectors failed: error=%d", pif_error);
		return FALSE;
	}
	t_half = (*pif_act_timer1us)();
	if (!pifNorFlash_Erase(p_flash, s_test_block + 0x1234, NFU_BLOCK_32KB)) {
		pifLog_Printf(LT_ERROR, "32KB erase failed: error=%d", pif_error);
		return FALSE;
	}
	t_half = (*pif_act_timer1us)() - t_half;
	marked = _markedSectors(p_flash, &cleared);
	if (marked != 8 || cleared != 8) {
		pifLog_Printf(LT_ERROR, "A 32KB erase left %ld marked and %lu cleared, not 8 and 8", (long)marked,
				(unsigned long)cleared);
		return FALSE;
	}
	pifLog_Print(LT_INFO, "32KB erase cleared its eight sectors and left the eight above them");

	// And a 64KB block is the whole of it, from an address anywhere inside.
	if (!_markSectors(p_flash)) {
		pifLog_Printf(LT_ERROR, "Marking the sectors failed: error=%d", pif_error);
		return FALSE;
	}
	t_block = (*pif_act_timer1us)();
	if (!pifNorFlash_Erase(p_flash, s_test_block + 0xABCD, NFU_BLOCK_64KB)) {
		pifLog_Printf(LT_ERROR, "64KB erase failed: error=%d", pif_error);
		return FALSE;
	}
	t_block = (*pif_act_timer1us)() - t_block;
	marked = _markedSectors(p_flash, &cleared);
	if (marked != 0 || cleared != 16) {
		pifLog_Printf(LT_ERROR, "A 64KB erase left %ld marked and %lu cleared, not 0 and 16", (long)marked,
				(unsigned long)cleared);
		return FALSE;
	}
	pifLog_Print(LT_INFO, "64KB erase cleared all sixteen");

	pifLog_Printf(LT_INFO, "Erase times: 4KB %luus, 32KB %luus, 64KB %luus", (unsigned long)t_sector,
			(unsigned long)t_half, (unsigned long)t_block);
	// Per kilobyte, which is the number that decides whether an area is cleared in sectors or in blocks.
	pifLog_Printf(LT_INFO, "  per KB: 4KB %luus, 32KB %luus, 64KB %luus", (unsigned long)(t_sector / 4),
			(unsigned long)(t_half / 32), (unsigned long)(t_block / 64));
	if (t_block) {
		pifLog_Printf(LT_INFO, "  the whole %lu KB chip: %lu s in sectors, %lu s in 64KB blocks",
				(unsigned long)(p_flash->_capacity / 1024),
				(unsigned long)((uint64_t)t_sector * (p_flash->_capacity / PIF_NOR_FLASH_SECTOR_SIZE) / 1000000UL),
				(unsigned long)((uint64_t)t_block * (p_flash->_capacity / PIF_NOR_FLASH_BLOCK_SIZE) / 1000000UL));
	}
	return TRUE;
}

/**
 * @fn _leftAloneTest
 * @brief The erase that is started and not waited for: what a task that has a deadline to keep uses.
 *
 * pifNorFlash_EraseSector() holds the CPU for the whole erase, tens of milliseconds and a few hundred at
 * worst, which a flight loop cannot give up. pifNorFlash_StartEraseSector() comes back at once and
 * pifNorFlash_CheckBusy() says when it is over; until then every other access to the chip is refused with
 * E_INVALID_STATE rather than being allowed to disturb it.
 *
 * The loop below polls on the spot, which is not what the pair is for -- an application returns from its task
 * between polls and lets everything else run -- but it is what shows the two of them working, and it measures
 * the same erase from the outside.
 */
static BOOL _leftAloneTest(PifNorFlash *p_flash)
{
	uint32_t start, polls = 0, t;
	BOOL busy = TRUE;
	uint8_t b = 0x00;

	if (!pifNorFlash_Program(p_flash, s_test_block, &b, 1)) {
		pifLog_Printf(LT_ERROR, "Program before the erase failed: error=%d", pif_error);
		return FALSE;
	}

	t = (*pif_act_timer1us)();
	if (!pifNorFlash_StartEraseSector(p_flash, s_test_block)) {
		pifLog_Printf(LT_ERROR, "Starting the erase failed: error=%d", pif_error);
		return FALSE;
	}
	// While it runs the chip is the erase's and nothing else gets at it. A caller that ignored this would be
	// reading the bytes of a sector that is in the middle of becoming ones.
	if (pifNorFlash_Read(p_flash, s_test_block, &b, 1) || pif_error != E_INVALID_STATE) {
		pifLog_Printf(LT_ERROR, "A read during the erase was not refused: error=%d", pif_error);
		return FALSE;
	}

	start = pif_cumulative_timer1ms;
	while (busy) {
		if (!pifNorFlash_CheckBusy(p_flash, &busy)) {
			pifLog_Printf(LT_ERROR, "CheckBusy failed: error=%d", pif_error);
			return FALSE;
		}
		polls++;
		if (busy && pif_cumulative_timer1ms - start > POLL_LIMIT_MS) {
			pifLog_Printf(LT_ERROR, "The erase was still going after %dms", POLL_LIMIT_MS);
			return FALSE;
		}
	}
	t = (*pif_act_timer1us)() - t;

	// One poll is a four byte conversation, so the count is also how much of the bus an erase costs when it
	// is watched this closely. A task that came back every few milliseconds instead would use a handful.
	pifLog_Printf(LT_INFO, "Erase left alone: over in %luus, %lu polls of the status register",
			(unsigned long)t, (unsigned long)polls);

	if (!pifNorFlash_Read(p_flash, s_test_block, &b, 1)) {
		pifLog_Printf(LT_ERROR, "Read after the erase failed: error=%d", pif_error);
		return FALSE;
	}
	if (b != 0xFF) {
		pifLog_Printf(LT_ERROR, "The sector reads %02X after the erase, not FF", b);
		return FALSE;
	}
	pifLog_Print(LT_INFO, "  the sector came out erased, and reads were refused while it ran");
	return TRUE;
}

/**
 * @fn _taskFlash
 * @brief Finds the chip and runs the tests once. A bus with nothing on it is looked at again every period, so
 *        a chip wired up after the board came on is still picked up.
 *
 * The chip holds the CPU for every erase here, and a pif task runs to its end before the next one gets a
 * turn, so the LED stops blinking while this runs. _leftAloneTest() is about the one way out of that.
 */
static uint32_t _taskFlash(PifTask *p_task)
{
	(void)p_task;

	if (s_done) return 0;

	s_p_flash = boardNorFlashGet();
	if (!s_p_flash) {
		pifLog_Printf(LT_WARN, "Nothing answered on the bus: error=%d%s", pif_error,
				pif_error == E_CANNOT_FOUND ? " (no JEDEC ID: check CS, MISO and 3.3V)" : "");
		return 0;
	}
	s_done = TRUE;

	_printInfo(s_p_flash);
	if (s_p_flash->_capacity < PIF_NOR_FLASH_BLOCK_SIZE) {
		pifLog_Print(LT_WARN, "The chip is smaller than one 64KB block: no write test");
		return 0;
	}
	s_test_block = s_p_flash->_capacity - PIF_NOR_FLASH_BLOCK_SIZE;
	pifLog_Printf(LT_WARN, "The tests erase the last 64KB of the chip, from %08lX",
			(unsigned long)s_test_block);

	if (!_eraseProgramTest(s_p_flash)) return 0;
	_readBench(s_p_flash);
	if (!_blockEraseTest(s_p_flash)) return 0;
	if (!_leftAloneTest(s_p_flash)) return 0;
	pifLog_Print(LT_INFO, "All tests passed");
	return 0;
}

BOOL appSetup()
{
	if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;										// 500ms
	g_led_l._p_task->name = "LedL";
	pifLed_SBlinkOn(&g_led_l, 1 << 0);

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***           ex_nor_flash           ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");

	if (!pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, RETRY_PERIOD * 1000, _taskFlash, NULL, TRUE))
		return FALSE;

	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d", pifTaskManager_Count(), TASK_SIZE,
			pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
	return TRUE;
}
