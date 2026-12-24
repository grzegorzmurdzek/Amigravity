#ifndef MC_ITEM_H
#define MC_ITEM_H

#include <exec/types.h>
#include <workbench/startup.h>

/* What a file dropped on a Dock icon does */
#define MC_DROP_ADD   0   /* becomes a new Dock item */
#define MC_DROP_OPEN  1   /* the item's program opens it */
#define MC_DROP_CMD   2   /* handed to drop_cmd */

/* The name under a Dock icon */
#define MC_CAPTION_COMMON 0   /* as the settings of the Dock say */
#define MC_CAPTION_SHOW   1
#define MC_CAPTION_HIDE   2

/* The user's own settings of one Dock item; an empty string means "as usual". */
typedef struct McItemExtra {
    char label[40];       /* shown instead of the file name */
    char icon[120];       /* another icon, without ".info" */
    char middle[120];     /* run by the middle mouse button */
    char menu_label[32];  /* first entry of the item's menu */
    char menu_cmd[120];
    char drop_cmd[120];   /* {} stands for the dropped files */
    char open[120];       /* plugin icons: the program a click opens */
    UBYTE drop_mode;      /* MC_DROP_* */
    UBYTE caption;        /* MC_CAPTION_* */
} McItemExtra;

/* A program or drawer, the way a double click in Workbench would. */
void item_launch(const char *path);
/* A program, drawer, document or AmigaDOS command line. */
void item_run(const char *cmd);
/* Files dropped on an item whose drop_mode is not MC_DROP_ADD. */
void item_drop(const char *program, const McItemExtra *x, const struct WBArg *args, LONG count);
/* Now and then: frees what programs started from project icons left behind. */
void item_reap(void);
void item_cleanup(void);

#endif
