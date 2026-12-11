#include "main.h"
#include "app_port.h"


static PifUart s_uart_log;

static uint16_t s_usLogTx;
static uint8_t s_ucLogRx;


uint32_t actMicros()
{
    return htim2.Instance->CNT;
}

static BOOL actLogStartTransfer(PifUart *p_uart)
{
	uint8_t *pucData, ucState;

	s_usLogTx = 0;
	ucState = pifUart_StartGetTxData(p_uart, &pucData, &s_usLogTx);
	if (ucState & PIF_UART_SEND_DATA_STATE_DATA) {
		HAL_UART_Transmit_IT(&huart2, pucData, s_usLogTx);
		return TRUE;
	}
	return FALSE;
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
	uint8_t *pucData, ucState;

	if (huart->Instance == USART2) {
		ucState = pifUart_EndGetTxData(&s_uart_log, s_usLogTx);
		if (!(ucState & PIF_UART_SEND_DATA_STATE_EMPTY)) {
			s_usLogTx = 0;
			ucState = pifUart_StartGetTxData(&s_uart_log, &pucData, &s_usLogTx);
			if (ucState & PIF_UART_SEND_DATA_STATE_DATA) {
				HAL_UART_Transmit_IT(huart, pucData, s_usLogTx);
			}
		}
	}
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
	if (huart->Instance == USART2) {
		pifUart_PutRxByte(&s_uart_log, s_ucLogRx);
		HAL_UART_Receive_IT(huart, &s_ucLogRx, 1);
	}
}

static void evtLedToggle(PifContext *p_context)
{
	static BOOL sw = OFF;

	(void)p_context;

    HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, sw);
	sw ^= 1;
}

/* --------------------------------------------------------------------------------------------------------
 * The SD card of the board, behind one PifSd, on either of the two buses a Nucleo-F411RE can reach it by.
 * SD_BUS of app_port.h picks which of them is built.
 *
 * SD_BUS_SPI drives SPI2 through the HAL and hands the bytes to pif_sd_spi, which does the card protocol in
 * its SPI mode. SPI1 would have put the clock on PA5, which is the user LED LD2 of this board, so SPI2 it is.
 * SPI2 itself belongs to CubeMX here: ex_sd.ioc has the pins, MX_SPI2_Init() of main.c brings the peripheral
 * up and HAL_SPI_MspInit() of stm32f4xx_hal_msp.c the three lines. None of that is repeated below, so moving
 * a pin in CubeMX moves it for this file too and a regeneration cannot leave the two disagreeing.
 *
 * SD_BUS_SDIO drives the SDIO peripheral and hands pif_sd_sdio the four things it asks of a port: a command
 * with its answer, a block read, a block write and the clock and bus width. The registers are driven here,
 * because the card identification of stm32f4xx_hal_sd.c is the one thing pif_sd_sdio already is, and two of
 * them cannot both own a card.
 *
 * SDIO is in ex_sd.ioc all the same, so that the pins live in one place, and what this file takes from what
 * CubeMX generates is exactly the pin setup: HAL_SD_MspInit() of stm32f4xx_hal_msp.c. HAL_SD_Init() is what
 * must not run, and MX_SDIO_SD_Init() of main.c is the one place it is called from -- see the README on
 * turning that call off in CubeMX. Nothing here depends on whether it ran: pif_sd_sdio opens with CMD0, which
 * puts a card back to idle whatever state it was left in.
 *
 * The other way round, main.c brings SPI2 up in an SD_BUS_SDIO build too, since the .ioc has it: that costs
 * three pins nothing else wants (PB10, PC2, PC3) and no SDIO line, so it is left alone.
 *
 * Both of them hold the CPU while the card works, which is what the pifSd_ functions say they do.
 * -------------------------------------------------------------------------------------------------------- */

#if SD_BUS == SD_BUS_SPI

#include "communication/pif_spi.h"
#include "storage/pif_sd_spi.h"


/* The chip select, which ex_sd.ioc has as a plain output on PB12 rather than as SPI2_NSS: the card needs it
 * held low across a whole command, its answer and its data, which the hardware NSS does not do. These two
 * lines are the one thing here that has to agree with the .ioc by hand. Giving PB12 a GPIO label in CubeMX
 * would generate SD_CS_Pin and SD_CS_GPIO_Port in main.h and take even that away. */
#define SD_SPI_CS_PORT			GPIOB
#define SD_SPI_CS_PIN			GPIO_PIN_12

#define SD_SPI_TIMEOUT			100		/**< Longest one HAL transfer may take, in ms */
#define SD_SPI_FILL_CHUNK		64		/**< Bytes of 0xFF sent at a time when the card is only being clocked */


static PifSpiPort s_spi;					/* the bus, with the card the only thing on it */
static PifSdSpi s_sd;
static BOOL s_ready;
static uint8_t s_fill[SD_SPI_FILL_CHUNK];	/* all 0xFF */


static void _actSelect(PifSpiDevice *p_owner, BOOL select)
{
	(void)p_owner;

	HAL_GPIO_WritePin(SD_SPI_CS_PORT, SD_SPI_CS_PIN, select ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

static BOOL _actTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	uint16_t n;

	(void)p_owner;

	if (p_write) {
		if (p_read) {
			return HAL_SPI_TransmitReceive(&hspi2, (uint8_t *)p_write, p_read, (uint16_t)size,
					SD_SPI_TIMEOUT) == HAL_OK;
		}
		return HAL_SPI_Transmit(&hspi2, (uint8_t *)p_write, (uint16_t)size, SD_SPI_TIMEOUT) == HAL_OK;
	}

	/* Nothing to send: the card is clocked with 0xFF bytes, which HAL_SPI_Receive() would not put out by
	 * itself -- it sends whatever happens to be in the data register. */
	while (size) {
		n = size > SD_SPI_FILL_CHUNK ? SD_SPI_FILL_CHUNK : (uint16_t)size;
		if (p_read) {
			if (HAL_SPI_TransmitReceive(&hspi2, s_fill, p_read, n, SD_SPI_TIMEOUT) != HAL_OK) return FALSE;
			p_read += n;
		}
		else if (HAL_SPI_Transmit(&hspi2, s_fill, n, SD_SPI_TIMEOUT) != HAL_OK) return FALSE;
		size -= n;
	}
	/* A port that says the bytes did not move gets pif_spi's E_TRANSFER_FAILED, so a bus that timed out is
	 * told apart from a card that answered nothing. */
	return TRUE;
}

/**
 * The clock the device asked for, as the nearest prescaler at or below it. pif_spi calls this with the chip
 * select high, which is where the peripheral may be re-initialised.
 *
 * SPI2 sits on APB1, 42MHz here: the card asks for 400kHz while it starts and gets /128, 328kHz, and asks for
 * 25MHz afterwards and gets /2, 21MHz.
 */
static void _actSetup(PifSpiDevice *p_owner)
{
	uint32_t pclk = HAL_RCC_GetPCLK1Freq();
	uint32_t div = 2, br = 0;

	while (br < 7 && pclk / div > p_owner->_hz) {
		div <<= 1;
		br++;
	}
	hspi2.Init.BaudRatePrescaler = br << SPI_CR1_BR_Pos;
	HAL_SPI_Init(&hspi2);
}

/**
 * What the bus needs beyond the SPI port CubeMX has already set up: the chip select released, and the buffer
 * of 0xFF the card is clocked with. The prescaler the .ioc asks MX_SPI2_Init() for does not matter: _actSetup()
 * puts the right one there before the first byte goes out.
 */
static BOOL _spiSetup(void)
{
	memset(s_fill, 0xFF, sizeof(s_fill));

	HAL_GPIO_WritePin(SD_SPI_CS_PORT, SD_SPI_CS_PIN, GPIO_PIN_SET);

	if (!pifSpiPort_Init(&s_spi, PIF_ID_AUTO, 1)) return FALSE;
	s_spi.act_select = _actSelect;
	s_spi.act_transfer = _actTransfer;
	s_spi.act_setup = _actSetup;
	return TRUE;
}

PifSd *boardSdGetCard(void)
{
	if (!s_ready) {
		if (!_spiSetup()) return NULL;
		s_ready = pifSdSpi_Init(&s_sd, PIF_ID_AUTO, &s_spi, NULL);
		if (!s_ready) return NULL;
	}
	return &s_sd.parent;
}


#else	/* SD_BUS == SD_BUS_SDIO */

#include "storage/pif_sd_sdio.h"


/** What the SDIO is clocked from: PLL48CLK, which SystemClock_Config() sets to 48MHz with PLLQ = 7. */
#define SD_SDIO_CLOCK			48000000

/** Data lines the card is actually wired with. Four is what the README's wiring has; a board or a module
 *  that brought only DAT0 out sets this to 1. Getting it wrong is not caught while the card is being found,
 *  because ACMD6 is a command and the card takes it whether or not the lines are there: it shows up later as
 *  every transfer failing the data CRC while the card itself reports no error at all. */
#define SD_SDIO_DATA_LINES		4

/** Clock once the card is identified, which is as fast as the build can read the FIFO rather than as fast as
 *  the card can go.
 *
 *  24MHz is the fastest step below the 25MHz of the default speed mode, and the card takes it, but this port
 *  moves the FIFO with the CPU and that is what sets the limit. _block() empties the FIFO in bursts of eight
 *  words, and at 24MHz over four lines eight words arrive every 2.67us. Counted in the disassembly, the inner
 *  loop costs 42 instructions a word at -O0, which STM32CubeIDE's Debug configuration uses: about 4.8us for
 *  eight, too slow, and the transfer ends in RXOVERR (E_OVERFLOW_BUFFER). At the -Os of Release it is 11
 *  instructions a word, about 1.7us, which keeps up. Hence the two values below.
 *
 *  It is worth knowing how little the faster clock buys for writing. A 512-byte sector is 43us on four lines
 *  at 24MHz, against the several milliseconds the card spends storing it: measured on a 2GB SDSC card, a
 *  sector took 7360us on average, so the bus is under one percent of it. Reading, which the card does not
 *  have to store anything for, is where the clock tells.
 *
 *  Raising it is not a matter of turning hardware flow control back on. That would stop the clock whenever
 *  the FIFO filled, and it is the very thing ST's errata says not to use -- see _actSetBus(). */
#ifdef DEBUG
	#define SD_SDIO_CARD_CLOCK		12000000
#else
	#define SD_SDIO_CARD_CLOCK		24000000
#endif

/** Data timeout in SDIO_CK cycles. The largest there is, which no card comes near. */
#define SD_SDIO_DATA_TIMEOUT	0xFFFFFFFF

/** Longest a command or a transfer may take, in ms. The peripheral times out long before this; it is here so
 *  that a wrongly set up bus cannot hang the firmware. */
#define SD_SDIO_TIMEOUT			200

#define SD_STA_CMD_CLEAR		(SDIO_STA_CCRCFAIL | SDIO_STA_CTIMEOUT | SDIO_STA_CMDREND | SDIO_STA_CMDSENT)
#define SD_STA_DATA_CLEAR		(SDIO_STA_DCRCFAIL | SDIO_STA_DTIMEOUT | SDIO_STA_DATAEND | SDIO_STA_DBCKEND | \
								 SDIO_STA_RXOVERR | SDIO_STA_TXUNDERR | SDIO_STA_STBITERR)
#define SD_STA_DATA_ERRORS		(SDIO_STA_DCRCFAIL | SDIO_STA_DTIMEOUT | SDIO_STA_RXOVERR | SDIO_STA_TXUNDERR | \
								 SDIO_STA_STBITERR)

#define SD_STATE_TRAN			4		/**< CURRENT_STATE of a card status: ready to move data */

/** Card status bits that say the card refused what it was asked. The state and the ready bit are not in it.
 *  Same mask pif_sd_sdio uses, kept here because the R1 of CMD17 and CMD24 is the port's to read. */
#define SD_STATUS_ERRORS		0xFDFFE008UL


static PifSdSdio s_sd;
static BOOL s_ready;


/**
 * @fn _clkdiv
 * @brief CLKDIV for a clock. SDIO_CK is SDIOCLK / (CLKDIV + 2). The division rounds the divider up, so the
 *        clock never comes out above the one that was asked for: 400kHz gives exactly 400kHz and the 25MHz
 *        pif_sd_sdio asks for lands on 24MHz.
 */
static uint32_t _clkdiv(uint32_t clock_hz)
{
	uint32_t div;

	if (!clock_hz) return 255;
	div = (SD_SDIO_CLOCK + clock_hz - 1) / clock_hz;
	if (div < 2) div = 2;
	if (div > 257) div = 257;
	return div - 2;
}

static BOOL _actCommand(PifSdSdio *p_owner, uint8_t cmd, uint32_t arg, PifSdioResp resp, uint32_t *p_resp)
{
	uint32_t cmdr, done, errors, sta, start;
	int words;

	(void)p_owner;

	switch (resp) {
	case PIF_SDIO_RESP_NONE:
		/* Nothing answers, so the command is over once it has gone out. */
		cmdr = 0;
		words = 0;
		done = SDIO_STA_CMDSENT;
		errors = 0;
		break;
	case PIF_SDIO_RESP_R2:
		cmdr = SDIO_CMD_WAITRESP;				/* 136-bit */
		words = 4;
		done = SDIO_STA_CMDREND;
		errors = SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL;
		break;
	case PIF_SDIO_RESP_R3:
		/* The OCR of an R3 carries no CRC. CMDREND and CCRCFAIL both mean "the card answered" and differ only
		 * on the CRC verdict, so a peripheral that checks one reports every R3 as CCRCFAIL and never as
		 * CMDREND. CCRCFAIL is therefore the answer here, not an error, and only CTIMEOUT -- nothing answered
		 * at all -- is a failure. stm32f4xx_ll_sdmmc.c's SDMMC_GetCmdResp3() reads the flags the same way.
		 *
		 * Waiting for CMDREND alone is what makes ACMD41 never finish, and with it every card look absent. */
		cmdr = SDIO_CMD_WAITRESP_0;				/* 48-bit */
		words = 1;
		done = SDIO_STA_CMDREND | SDIO_STA_CCRCFAIL;
		errors = SDIO_STA_CTIMEOUT;
		break;
	default:									/* R1, R1b, R6, R7 */
		/* R1b is sent as a short response, as the HAL of this part does: the busy the card then holds on DAT0
		 * is not a status bit of this peripheral. CMD13 is what waits a busy card out, in _block() below. */
		cmdr = SDIO_CMD_WAITRESP_0;
		words = 1;
		done = SDIO_STA_CMDREND;
		errors = SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL;
		break;
	}

	SDIO->ICR = SD_STA_CMD_CLEAR;
	SDIO->ARG = arg;
	SDIO->CMD = cmdr | SDIO_CMD_CPSMEN | ((uint32_t)cmd & SDIO_CMD_CMDINDEX);

	start = pif_cumulative_timer1ms;
	for (;;) {
		sta = SDIO->STA;
		if (sta & errors) {
			SDIO->ICR = SD_STA_CMD_CLEAR;
			pif_error = (sta & SDIO_STA_CTIMEOUT) ? E_TIMEOUT : E_WRONG_DATA;
			return FALSE;
		}
		if (sta & done) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, SD_SDIO_TIMEOUT)) {
			SDIO->ICR = SD_STA_CMD_CLEAR;
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}
	SDIO->ICR = SD_STA_CMD_CLEAR;

	/* A long answer comes out of the four registers highest word first, which is the order pif_sd_sdio reads a
	 * CID or CSD in. */
	if (words > 0) p_resp[0] = SDIO->RESP1;
	if (words == 4) {
		p_resp[1] = SDIO->RESP2;
		p_resp[2] = SDIO->RESP3;
		p_resp[3] = SDIO->RESP4;
	}
	return TRUE;
}

/**
 * @fn _waitCardReady
 * @brief CMD13 until the card is in the transfer state, which is where a transfer may start.
 *
 * A card that has taken a sector goes on programming it, and nothing may go over the data lines until it is
 * done. _block() waits here before its command rather than after its transfer, so the last sector of a write
 * is left with the card and the bus is free while it stores it. That is what write_no_wait tells pif_sd_sdio:
 * it waits for the card itself where pifSd_Write() was asked for, and hands it to pifSd_IsBusy() where
 * pifSd_StartWrite() was, which is how a task writes a sector without being held for the card.
 */
static BOOL _waitCardReady(PifSdSdio *p_owner, uint16_t timeout_ms)
{
	uint32_t status, start = pif_cumulative_timer1ms;

	do {
		if (!_actCommand(p_owner, 13, (uint32_t)p_owner->parent._rca << 16, PIF_SDIO_RESP_R1, &status))
			return FALSE;
		if (((status >> 9) & 0x0F) == SD_STATE_TRAN) return TRUE;
	} while (!PIF_CHECK_ELAPSE_TIME_1MS(start, timeout_ms));
	pif_error = E_TIMEOUT;
	return FALSE;
}

/**
 * @fn _block
 * @brief One sector through the data path: CMD17 with p_read, CMD24 with p_write. The words go through the
 *        32-word FIFO half at a time, and hardware flow control lets the peripheral stop the card's clock
 *        whenever this loop is not keeping up.
 *
 * The order is the one the part asks for: a read has the data path set up before the command, a write after
 * it, because the card has to have taken the command before any data moves.
 */
/**
 * @fn _dataError
 * @brief Which failure the data path reports, kept apart because they send one looking in different places:
 *        nothing arrived in time, the lines did not deliver clean data, or the CPU did not empty or fill the
 *        FIFO in time.
 */
static PifError _dataError(uint32_t sta)
{
	if (sta & SDIO_STA_DTIMEOUT) return E_TIMEOUT;
	if (sta & (SDIO_STA_RXOVERR | SDIO_STA_TXUNDERR)) return E_OVERFLOW_BUFFER;
	return E_MISMATCH_CRC;		/* DCRCFAIL, or STBITERR: a data line that never started */
}

static BOOL _block(PifSdSdio *p_owner, uint32_t sector, uint8_t *p_read, const uint8_t *p_write)
{
	PifSd *p_sd = &p_owner->parent;
	uint32_t dctrl, sta, word, start;
	uint32_t i = 0;
	int k;

	/* A buffer that sits on a four byte boundary is moved a word at a time. Taking a word apart into bytes
	 * costs about four times as many instructions at -O0, the optimisation a Debug build uses, and that is
	 * the difference between keeping the FIFO ahead of the card and not: run it close to empty and the
	 * millisecond tick of pif is on its own enough to underrun a write or overrun a read. A caller normally
	 * hands over an aligned buffer, so the byte path below is the exception, kept for when it does not. */
	uint32_t *p_rword = ((uintptr_t)p_read & 3) ? NULL : (uint32_t *)p_read;
	const uint32_t *p_wword = ((uintptr_t)p_write & 3) ? NULL : (const uint32_t *)p_write;

	/* A card still storing the sector of a write before this one takes no command over the data lines, so it
	 * is waited for here, at the start. The transfer below then ends without waiting for anything. */
	if (!_waitCardReady(p_owner, p_sd->write_timeout)) return FALSE;

	dctrl = SDIO_DCTRL_DTEN | ((uint32_t)9 << SDIO_DCTRL_DBLOCKSIZE_Pos) | (p_read ? SDIO_DCTRL_DTDIR : 0);
	SDIO->ICR = SD_STA_DATA_CLEAR;

	/* Anything the last transfer left in the receive FIFO is thrown away before this one starts. A transfer
	 * that ended early -- a refused command, a CRC failure, a timeout -- leaves words behind, and this part
	 * has no bit that empties the FIFO. The next read would then take those stale words as its first ones
	 * and every word after would be shifted.
	 *
	 * That failure is a quiet one, which is why it is worth guarding against here rather than on each path
	 * that can fail. The CRC is checked by the hardware against what came over the wire, and the wire was
	 * fine: the sector arrives whole, no flag is raised, and the caller is handed a buffer that is simply
	 * wrong. A file system reads a FAT of nonsense and believes it. */
	while (SDIO->STA & SDIO_STA_RXDAVL) (void)SDIO->FIFO;
	SDIO->DTIMER = SD_SDIO_DATA_TIMEOUT;
	SDIO->DLEN = PIF_SD_SECTOR_SIZE;

	if (p_read) {
		SDIO->DCTRL = dctrl;
		if (!_actCommand(p_owner, 17, pifSd_Address(p_sd, sector), PIF_SDIO_RESP_R1, &sta)) {
			SDIO->DCTRL = 0;
			return FALSE;
		}
	}
	else {
		if (!_actCommand(p_owner, 24, pifSd_Address(p_sd, sector), PIF_SDIO_RESP_R1, &sta)) return FALSE;
		SDIO->DCTRL = dctrl;
	}

	/* The R1 of the command has to be read, and this is the only chance to. A card that refuses the command
	 * says so in it and then sends nothing, which would otherwise be sat out as a data timeout and reported
	 * as one. Worse, the error bits of a card status are cleared by being reported, so the CMD13 that
	 * pif_sd_sdio reads after a failure comes back clean and the reason is gone for good. */
	if (sta & SD_STATUS_ERRORS) {
		SDIO->DCTRL = 0;
		pif_error = E_ACCESS_FAILED;
		return FALSE;
	}

	/* The first byte of the stream is the lowest byte of the first word, so the bytes are taken apart and put
	 * together here rather than read as words, which also keeps an unaligned buffer safe. */
	start = pif_cumulative_timer1ms;
	while (i < PIF_SD_SECTOR_SIZE) {
		sta = SDIO->STA;
		if (sta & SD_STA_DATA_ERRORS) {
			pif_error = _dataError(sta);
			SDIO->ICR = SD_STA_DATA_CLEAR;
			SDIO->DCTRL = 0;
			return FALSE;
		}
		if (p_read) {
			if (!(sta & SDIO_STA_RXFIFOHF)) goto check_time;
			if (p_rword) {
				for (k = 0; k < 8; k++) p_rword[k] = SDIO->FIFO;
				p_rword += 8;
				i += 32;
			}
			else {
				for (k = 0; k < 8; k++) {
					word = SDIO->FIFO;
					p_read[i] = (uint8_t)word;
					p_read[i + 1] = (uint8_t)(word >> 8);
					p_read[i + 2] = (uint8_t)(word >> 16);
					p_read[i + 3] = (uint8_t)(word >> 24);
					i += 4;
				}
			}
		}
		else {
			if (!(sta & SDIO_STA_TXFIFOHE)) goto check_time;
			if (p_wword) {
				for (k = 0; k < 8; k++) SDIO->FIFO = p_wword[k];
				p_wword += 8;
				i += 32;
			}
			else {
				for (k = 0; k < 8; k++) {
					word = (uint32_t)p_write[i] | ((uint32_t)p_write[i + 1] << 8) |
							((uint32_t)p_write[i + 2] << 16) | ((uint32_t)p_write[i + 3] << 24);
					SDIO->FIFO = word;
					i += 4;
				}
			}
		}
		continue;
check_time:
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, SD_SDIO_TIMEOUT)) {
			pif_error = E_TIMEOUT;
			SDIO->ICR = SD_STA_DATA_CLEAR;
			SDIO->DCTRL = 0;
			return FALSE;
		}
	}

	start = pif_cumulative_timer1ms;
	for (;;) {
		sta = SDIO->STA;
		if (sta & SD_STA_DATA_ERRORS) {
			pif_error = _dataError(sta);
			SDIO->ICR = SD_STA_DATA_CLEAR;
			SDIO->DCTRL = 0;
			return FALSE;
		}
		if (sta & SDIO_STA_DATAEND) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, SD_SDIO_TIMEOUT)) {
			pif_error = E_TIMEOUT;
			SDIO->ICR = SD_STA_DATA_CLEAR;
			SDIO->DCTRL = 0;
			return FALSE;
		}
	}
	SDIO->ICR = SD_STA_DATA_CLEAR;
	SDIO->DCTRL = 0;

	return TRUE;		/* the card stores a written sector from here on, with the bus free */
}

/* A sector at a time, which keeps this example to what can be read straight off the reference manual. CMD18
 * and CMD25 would carry a run of sectors in one go, with a CMD12 to stop it; the four line bus is where most
 * of the speed of SD mode comes from, not from that. */
static BOOL _actRead(PifSdSdio *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count)
{
	uint32_t i;

	for (i = 0; i < count; i++) {
		if (!_block(p_owner, sector + i, p_data + i * PIF_SD_SECTOR_SIZE, NULL)) return FALSE;
	}
	return TRUE;
}

static BOOL _actWrite(PifSdSdio *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	uint32_t i;

	for (i = 0; i < count; i++) {
		if (!_block(p_owner, sector + i, NULL, p_data + i * PIF_SD_SECTOR_SIZE)) return FALSE;
	}
	return TRUE;
}

static void _actSetBus(PifSdSdio *p_owner, uint32_t clock_hz, uint8_t width)
{
	(void)p_owner;

	/* Hardware flow control, CLKCR bit 14, is left off on purpose. ST's errata for this part (ES0287, SDIO
	 * hardware flow control) says enabling it can glitch the clock and write wrong data, with a CRC error
	 * flagged in SDIO_STA, and gives not using it as the workaround.
	 *
	 * The FIFO is safe without it here because _block() empties it in bursts of 8 words whenever it is half
	 * full, leaving 24 words of slack. At 24MHz over four lines the card fills 8 words in 2.7us and the loop
	 * takes about 1.2us at 84MHz, so the CPU stays ahead. A CPU that did fall behind would set RXOVERR or
	 * TXUNDERR, which _dataError() reports apart from a CRC failure. */
	SDIO->CLKCR = SDIO_CLKCR_CLKEN | _clkdiv(clock_hz) | (width == 4 ? SDIO_CLKCR_WIDBUS_0 : 0);
}

/**
 * @fn _sdioSetup
 * @brief The peripheral as pif_sd_sdio wants to find it: powered, clocked slowly, nothing interrupting.
 *
 * The pins and the peripheral clock are CubeMX's: ex_sd.ioc has SDIO_D0..D3 on PC8..PC11, CK on PC12 and CMD
 * on PD2, and HAL_SD_MspInit() sets them. Calling it rather than repeating it is what keeps the two from
 * disagreeing after a regeneration. The handle is wanted only so that MspInit recognises which peripheral it
 * is being asked about, and it is filled in here because MX_SDIO_SD_Init(), which would otherwise have done
 * it, is the call the README asks CubeMX not to generate.
 */
static void _sdioSetup(void)
{
	hsd.Instance = SDIO;
	HAL_SD_MspInit(&hsd);

	SDIO->POWER = 0;
	SDIO->CLKCR = SDIO_CLKCR_CLKEN | _clkdiv(PIF_SD_SDIO_START_CLOCK);
	SDIO->DCTRL = 0;
	SDIO->MASK = 0;					/* everything is polled */
	SDIO->POWER = SDIO_POWER_PWRCTRL;	/* power on: the clock starts, which is the 74 cycles a card wants */
}

PifSd *boardSdGetCard(void)
{
	if (!s_ready) {
		_sdioSetup();
		s_ready = pifSdSdio_Init(&s_sd, PIF_ID_AUTO, _actCommand, _actRead, _actWrite, _actSetBus);
		if (!s_ready) return NULL;
		s_sd.use_4bit = SD_SDIO_DATA_LINES == 4;
		s_sd.clock_hz = SD_SDIO_CARD_CLOCK;
		s_sd.write_no_wait = TRUE;		/* _block() waits for the card before a transfer, not after one */
	}
	return &s_sd.parent;
}

#endif	/* SD_BUS */


BOOL portSetup()
{
	HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);

	if (!pifTaskManager_Init(TASK_SIZE, 1)) return FALSE;

	if (!pifTimerManager_Init(&g_timer_1ms, PIF_ID_AUTO, 1000, TIMER_1MS_SIZE)) return FALSE;		// 1000us

	if (!pifUart_Init(&s_uart_log, PIF_ID_AUTO, huart2.Init.BaudRate)) return FALSE;
	if (!pifUart_AttachTxTask(&s_uart_log, PIF_ID_AUTO, TM_EXTERNAL, 0, NULL)) return FALSE;
	if (!pifUart_AttachRxTask(&s_uart_log, PIF_ID_AUTO, TM_PERIOD, 200000, NULL)) return FALSE;		// 200ms
	if (!pifUart_AllocRxBuffer(&s_uart_log, 64)) return FALSE;										// 64bytes
	if (!pifUart_AllocTxBuffer(&s_uart_log, 128)) return FALSE;										// 128bytes
	s_uart_log.act_start_transfer = actLogStartTransfer;

	HAL_UART_Receive_IT(&huart2, &s_ucLogRx, 1);

	/* A command that prints many lines at once fills the transmit buffer faster than the UART empties it, and
	 * it has no chance to empty while the command holds the task. "cat" is the one here: 64 lines of a text
	 * file, each kept as 3 bytes of header and its text, so 4KB carries a file of ordinary line lengths whole.
	 * The lines that do not fit are lost, which is why "cat" reads pifLog_DropCount() and says so. */
	if (!pifLog_InitHeap(4096)) return FALSE;										/* 4096bytes */
	if (!pifLog_AttachUart(&s_uart_log, 256)) return FALSE;											// 256bytes

	g_timer_led = pifTimerManager_Add(&g_timer_1ms, TT_REPEAT);
	if (!g_timer_led) return FALSE;
	pifTimer_AttachEvtFinish(g_timer_led, evtLedToggle, NULL, FALSE);

	return TRUE;
}
