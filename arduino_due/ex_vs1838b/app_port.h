#ifndef APP_PORT_H
#define APP_PORT_H


#include "core/pif_log.h"
#include "input/pif_vs1838b.h"


#define TASK_SIZE				3


extern PifVs1838b g_vs1838b;


BOOL portSetup();
BOOL appSetup();


#endif	// APP_PORT_H
