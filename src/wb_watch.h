#ifndef MC_WB_WATCH_H
#define MC_WB_WATCH_H

#include <exec/types.h>

/* Call often. TRUE once, when the Workbench backdrop was changed in the
 * WBPattern preferences and the new one has had time to appear. */
BOOL wbwatch_tick(void);

#endif
