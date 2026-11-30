/*---------------------------------------------------------------------------/
/  FatFs - Configuration for ex_sd_fatfs (FatFs R0.12c, ffconf revision 68300)
/
/  One volume, the SD card. FAT12/16/32, long file names, no RTOS. The source of FatFs itself is shared at
/  pif-example/third_party/fatfs and is untouched; this file is what makes it fit this example.
/  See ffconf_template.h of FatFs for what each option does.
/---------------------------------------------------------------------------*/

#define _FFCONF 68300	/* Revision ID */

/* Function configuration */
#define _FS_READONLY	0		/* the example writes */
#define _FS_MINIMIZE	0		/* full API: f_opendir, f_unlink and the rest the CLI uses */
#define	_USE_STRFUNC	1		/* f_gets and f_printf, which "cat" and "write" are built on */
#define _USE_FIND		0
#define	_USE_MKFS		1		/* f_mkfs: "mkfs yes" formats a blank card, so one can be used straight away */
#define	_USE_FASTSEEK	0
#define	_USE_EXPAND		0
#define _USE_CHMOD		0
#define _USE_LABEL		0
#define	_USE_FORWARD	0

/* Locale and namespace */
#define _CODE_PAGE	437
#define	_USE_LFN	1			/* long file names, with a static working buffer. Only one task may use it at a
								   time, which _FS_REENTRANT below says is so. It needs ff_convert() and
								   ff_wtoupper(), which pif_fatfs.c of pif gives */
#define	_MAX_LFN	64			/* FILINFO holds fname[_MAX_LFN + 1], so this is what a name costs wherever one
								   is kept. 64 is long enough to read what a PC wrote; the template's 255 would
								   cost 192 bytes more in every FILINFO */
#define	_LFN_UNICODE	0
#define _STRF_ENCODE	3
#define _FS_RPATH	0			/* no current directory: a path is always from the root */

/* Drive / volume */
#define _VOLUMES	1
#define _STR_VOLUME_ID	0
#define _VOLUME_STRS	"SD"
#define	_MULTI_PARTITION	0
#define	_MIN_SS		512
#define	_MAX_SS		512			/* PIF_SD_SECTOR_SIZE */
#define	_USE_TRIM	0
#define _FS_NOFSINFO	0

/* System */
#define	_FS_TINY	0
#define _FS_EXFAT	0			/* cards up to 32GB come as FAT32; format a larger one as FAT32 */
#define _FS_NORTC	0			/* get_fattime() in pif_fatfs.c of pif reads the clock of pif, which the "date"
								   command sets */
#define	_FS_LOCK	0
#define _FS_REENTRANT	0		/* one task uses the card */
#define _FS_TIMEOUT		1000
#define	_SYNC_t			int
