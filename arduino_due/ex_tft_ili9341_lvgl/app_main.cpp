#include "app_port.h"

#include "filter/pif_noise_filter_int16.h"

#include <lvgl.h>


PifLed g_led_l;
PifIli9341 g_ili9341;
PifTimerManager g_timer_1ms;
PifSpiPort g_spi_port;
PifTsc2046 g_tsc2046;

static uint8_t backlight = 50;

static PifTask* p_task = NULL;

// A tenth of the panel, which LVGL redraws one piece at a time.
// 2 bytes a pixel, because lv_conf.h sets LV_COLOR_DEPTH to 16.
#define DRAW_BUF_SIZE			(ILI9341_HEIGHT * ILI9341_WIDTH / 10 * 2)

static lv_display_t *p_disp;
static lv_indev_t *p_indev;
static uint8_t draw_buf[DRAW_BUF_SIZE] __attribute__((aligned(4)));	// LV_DRAW_BUF_ALIGN

static int _CmdBackLight(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdTouchCalibration(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);
static int _CmdExample(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry);

const PifLogCmdEntry c_psCmdTable[] = {
	{ "help", pifLog_CmdHelp, "This command", NULL },
	{ "version", pifLog_CmdPrintVersion, "Print version", NULL },
	{ "task", pifLog_CmdPrintTask, "Print task", NULL },
	{ "status", pifLog_CmdSetStatus, "Set and print status", NULL },
	{ "bl", _CmdBackLight, "Change Back Light", NULL },
	{ "tc", _CmdTouchCalibration, "Touch Calibration", NULL },
	{ "ex", _CmdExample, "Example", NULL },

	{ NULL, NULL, NULL, NULL }
};


static void event_handler(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_CLICKED) {
    	pifLog_Print(LT_INFO, "Clicked");
    }
    else if (code == LV_EVENT_VALUE_CHANGED) {
    	pifLog_Print(LT_INFO, "Toggled");
    }
}

static void lv_example_btn_1(void)
{
    lv_obj_t * label;

    lv_obj_t * btn1 = lv_button_create(lv_screen_active());
    lv_obj_add_event_cb(btn1, event_handler, LV_EVENT_ALL, NULL);
    lv_obj_align(btn1, LV_ALIGN_CENTER, 0, -40);

    label = lv_label_create(btn1);
    lv_label_set_text(label, "Button");
    lv_obj_center(label);

    lv_obj_t * btn2 = lv_button_create(lv_screen_active());
    lv_obj_add_event_cb(btn2, event_handler, LV_EVENT_ALL, NULL);
    lv_obj_align(btn2, LV_ALIGN_CENTER, 0, 40);
    lv_obj_add_flag(btn2, LV_OBJ_FLAG_CHECKABLE);
    lv_obj_set_height(btn2, LV_SIZE_CONTENT);

    label = lv_label_create(btn2);
    lv_label_set_text(label, "Toggle");
    lv_obj_center(label);
}

static int _CmdBackLight(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	if (argc == 0) {
		pifLog_Printf(LT_NONE, "  BackLight=%u\n", backlight);
		return PIF_LOG_CMD_NO_ERROR;
	}
	else if (argc > 0) {
		int bl = atoi(argv[0]);
		if (bl < 0) backlight = 0;
		else if (bl > 100) backlight = 100;
		else backlight = bl;
		if (g_ili9341.parent.act_backlight) (*g_ili9341.parent.act_backlight)(backlight);
		pifLog_Printf(LT_NONE, "  BackLight=%u\n", backlight);
		return PIF_LOG_CMD_NO_ERROR;
	}

	return PIF_LOG_CMD_TOO_FEW_ARGS;
}

static void _evtTouchCalibration(PifTouchScreen* p_owner, BOOL result)
{
	(void)p_owner;

	if (result) {
		pifLog_Printf(LT_INFO, "Touch calibration is success");

		lv_obj_t * my_rect = lv_obj_create(lv_screen_active());
	    lv_obj_set_size(my_rect , ILI9341_HEIGHT, ILI9341_WIDTH);
	    lv_obj_set_pos(my_rect , 0, 0);
	    lv_obj_set_style_bg_color(my_rect , lv_color_make(255, 255, 255), 0);
	}
	else {
		pifLog_Printf(LT_INFO, "Touch calibration is failure");
	}
}

static int _CmdTouchCalibration(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	// The touch task carries the calibration on from here and reports it through the callback.
	if (!pifTouchScreen_StartCalibration(&g_tsc2046.parent, _evtTouchCalibration)) {
		pifLog_Printf(LT_INFO, "Touch calibration is failure");
	}
	return PIF_LOG_CMD_NO_ERROR;
}

static int _CmdExample(int argc, char *argv[], const struct StPifLogCmdEntry *p_entry)
{
	(void)p_entry;

	pifLog_Printf(LT_INFO, "Example:1");
    lv_example_btn_1();
	return PIF_LOG_CMD_NO_ERROR;
}

static uint32_t _lvglTickGet()
{
	return pif_cumulative_timer1ms;
}

static uint32_t _taskLvglTimerHandler(PifTask *p_task)
{
	(void)p_task;

    lv_timer_handler(); /* let the GUI do its work */
	return 0;
}

/* Display flushing */
static void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    PifGraphics *p_gfx = pifIli9341_Graphics(&g_ili9341);

    // px_map holds the area as RGB565 pixels, which is what a PifColor is here.
    pifTftLcd_DrawArea(p_gfx, area->x1, area->y1, area->x2, area->y2, (PifColor*)px_map);

    lv_display_flush_ready(disp);
}

/*Read the touchpad*/
static void my_touchpad_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    uint16_t touchX, touchY;

    (void)indev;

    bool touched = g_tsc2046.parent._pressure;
    touchX = g_tsc2046.parent._x;
    touchY = g_tsc2046.parent._y;

    if (!touched) {
        data->state = LV_INDEV_STATE_RELEASED;
    }
    else {
        data->state = LV_INDEV_STATE_PRESSED;

        /*Set the coordinates*/
        data->point.x = touchX;
        data->point.y = touchY;

		pifLog_Printf(LT_INFO, "Touch: %d x %d", touchX, touchY);
    }
}

BOOL appSetup()
{
    static PifNfInt16Average s_filter[2];
    static int16_t s_filter_buffer[2][5];
    lv_obj_t *my_rect;
    lv_obj_t *label;
    char LVGL_Arduino[30];

    if (!pifLed_AttachSBlink(&g_led_l, 500)) return FALSE;				// 500ms
    g_led_l._p_task->name = "LedL";
    pifLed_SBlinkOn(&g_led_l, 1 << 0);

    if (!pifLog_UseCommand(32, c_psCmdTable, "\nDebug> ")) return FALSE;	// 32bytes

	if (!pifNoiseFilterInt16_InitAverage(&s_filter[0], s_filter_buffer[0], 5)) return FALSE;	// touch x
	if (!pifNoiseFilterInt16_InitAverage(&s_filter[1], s_filter_buffer[1], 5)) return FALSE;	// touch y

	if (!pifTouchScreen_AttachFilter(&g_tsc2046.parent, &s_filter[0].parent, &s_filter[1].parent)) return FALSE;
	if (!pifTouchScreen_Start(&g_tsc2046.parent, NULL)) return FALSE;

	pifIli9341_SetRotation(&g_ili9341.parent, TLR_270_DEGREE);

    lv_init();

    /*LVGL counts its time in the pif millisecond tick*/
    lv_tick_set_cb(_lvglTickGet);

    /*Initialize the display. The resolution is the panel turned by 270 degrees.*/
    p_disp = lv_display_create(ILI9341_HEIGHT, ILI9341_WIDTH);
    if (!p_disp) return FALSE;
    lv_display_set_flush_cb(p_disp, my_disp_flush);
    lv_display_set_buffers(p_disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);

    /*Initialize the input device*/
    p_indev = lv_indev_create();
    if (!p_indev) return FALSE;
    lv_indev_set_type(p_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(p_indev, my_touchpad_read);

    my_rect = lv_obj_create(lv_screen_active());
    lv_obj_set_size(my_rect, ILI9341_HEIGHT, ILI9341_WIDTH);
    lv_obj_set_pos(my_rect, 0, 0);
    lv_obj_set_style_bg_color(my_rect, lv_color_make(255, 0, 0), 0);

    /* Create simple label */
    pif_Printf(LVGL_Arduino, 30, "Hello Arduino! v%d.%d.%d", lv_version_major(), lv_version_minor(), lv_version_patch());
    label = lv_label_create(lv_screen_active());
    lv_label_set_text(label, LVGL_Arduino);
    lv_obj_set_style_text_color(label, lv_color_make(0, 0, 0), 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);

    p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 5000, _taskLvglTimerHandler, NULL, TRUE);		// 5ms
    if (!p_task) return FALSE;
    p_task->name = "LVGL";

	pifLog_Print(LT_NONE, "\n\n****************************************\n");
	pifLog_Print(LT_NONE, "***       ex_tft_ili9341_lvgl        ***\n");
	pifLog_Printf(LT_NONE, "***       %s %s       ***\n", __DATE__, __TIME__);
	pifLog_Print(LT_NONE, "****************************************\n");
	pifLog_Printf(LT_INFO, "Task=%d/%d Timer=%d/%d\n", pifTaskManager_Count(), TASK_SIZE, pifTimerManager_Count(&g_timer_1ms), TIMER_1MS_SIZE);
    return TRUE;
}
