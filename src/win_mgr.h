#ifndef MC_WIN_MGR_H
#define MC_WIN_MGR_H

#include <exec/types.h>
#include <exec/ports.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#define MC_MAX_WINDOWS   48
#define MC_MAX_CACHE     32
#define MC_THUMB_MAX_W   360
#define MC_THUMB_MAX_H   240

#define MC_SNAP_LEFT     0
#define MC_SNAP_RIGHT    1
#define MC_SNAP_MAX      2
#define MC_SNAP_CENTER   3

typedef struct McWindowEntry {
    struct Window *win;
    struct Screen *scr;
    WORD left, top, width, height;
    WORD scr_width, scr_height;
    WORD scr_bar_height;
    BOOL is_active;
    BOOL is_front_screen;
    BOOL has_close_gadget;
    BOOL is_backdrop;
    BOOL is_wb_drawer;
    BOOL has_home;          /* its owner is a process with a program drawer */
    char title[96];
    char win_scr_title[96];
    char screen_title[64];
    char task_name[48];
    char cmd_name[96];
    struct Task *owner_task;
    struct BitMap *thumb_bm;
    UWORD thumb_w, thumb_h;
    BOOL thumb_full;
} McWindowEntry;

typedef struct McWindowList {
    McWindowEntry items[MC_MAX_WINDOWS];
    int count;
    struct Screen *front_screen;
    WORD front_w, front_h;
    WORD front_bar_h;
} McWindowList;

void win_mgr_init(void);
void win_mgr_shutdown(void);

void win_mgr_set_own_windows(struct Window *ov_win, struct Window *dock_win);
/* A window of our own task that still shows up in the Dock and Ops. */
void win_mgr_set_listed_window(struct Window *win);
/* TRUE if another program's window lies in front of win and overlaps it. */
BOOL win_mgr_is_covered(struct Window *win);
/* Somebody holds the front screen's layers, e.g. for an icon drag. Never waits. */
BOOL win_mgr_layers_busy(void);

/* Where our windows go: the front screen if it is the Workbench or a public screen (a
 * clone of it), else the Workbench, which may be behind. With all_screens the front
 * screen whatever it is. NULL: no Workbench. Not to be called under LockIBase. */
struct Screen *win_mgr_home_screen(BOOL all_screens);
/* Remembering and restoring the depth of a window that is closed and reopened:
 * the other program's window directly behind it (NULL if none). */
struct Window *win_mgr_window_behind(struct Window *win);
void win_mgr_restore_depth(struct Window *win, struct Window *behind);
/* calm: nobody uses the Amiga; one last picture, then none until somebody does. */
void win_mgr_capture_active(BOOL calm);
void win_mgr_capture_window(struct Window *target_win);
void win_mgr_attach_thumb(McWindowEntry *entry);
void win_mgr_capture_front_screen(struct Window *ignore_win, BOOL enable_snapshots);
void win_mgr_collect(McWindowList *out, struct Window *ignore_win,
                     BOOL include_backdrop, BOOL include_docks,
                     const char *ignore_titles, BOOL front_screen_only);
ULONG win_mgr_get_state_signature(BOOL include_backdrop, BOOL include_docks,
                                  const char *ignore_titles, BOOL front_screen_only);

BOOL win_mgr_switch_to(struct Window *target);
BOOL win_mgr_bring_group_to_front(struct Window *const *targets, int count);
void win_mgr_send_group_to_back(struct Window *const *targets, int count);
BOOL win_mgr_close_window(struct Window *target, struct MsgPort *reply_port);
BOOL win_mgr_snap(struct Window *target, int snap_mode);
void win_mgr_drain_replies(struct MsgPort *reply_port);

#endif
