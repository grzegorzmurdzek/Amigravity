#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include "wb_watch.h"
#include <proto/commodities.h>
#include <proto/icon.h>
#include <dos/dosextens.h>
#include <devices/timer.h>
#include <libraries/commodities.h>
#include <workbench/startup.h>
#include <exec/memory.h>

#include "amiga_rt.h"
#include "mc_locale.h"
#include "config.h"
#include "win_mgr.h"
#include "icon_cache.h"
#include "overlay.h"
#include "item.h"
#include "dock.h"
#include "docks.h"
#include "rmb_trap.h"
#include "screenbar.h"
#include "prefs_mui.h"
#include "version.h"
#include "perf.h"
#include "update.h"

const char ver_tag[] = MC_VERTAG;

struct ExecBase *SysBase = NULL;
struct DosLibrary *DOSBase = NULL;
struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase *GfxBase = NULL;
struct Library *LayersBase = NULL;
struct Library *CxBase = NULL;
struct Library *IconBase = NULL;
struct Library *CyberGfxBase = NULL;
struct Library *WorkbenchBase = NULL;
struct Library *UtilityBase = NULL;
struct Library *DataTypesBase = NULL;
struct Library *AslBase = NULL;
struct Library *MUIMasterBase = NULL;

#define EVT_HOTKEY 1
#define APPLY_MARK "ENV:Amigravity.apply"

static void arm_timer(struct timerequest *tr, BOOL *pending, ULONG ms) {
    if (!tr || *pending) return;
    tr->tr_node.io_Command = TR_ADDREQUEST;
    tr->tr_time.tv_secs = ms / 1000UL;
    tr->tr_time.tv_micro = (ms % 1000UL) * 1000UL;
    SendIO((struct IORequest *)tr);
    *pending = TRUE;
}

/* The Dock is ticked every 100 ms. While the cursor can still bring up a tooltip the
 * timer runs faster, and the tick proper happens only every 100 ms of it. */
#define TICK_MS 100UL
#define FAST_MS 20UL
#define CALM_MS 250UL           /* between two ticks while nobody uses the Amiga */
#define CALM_AFTER_MS 2000UL    /* that long without the mouse and the keyboard */

static void stop_timer(struct timerequest *tr, BOOL *pending) {
    if (!tr || !*pending) return;
    if (!CheckIO((struct IORequest *)tr)) {
        AbortIO((struct IORequest *)tr);
    }
    WaitIO((struct IORequest *)tr);
    *pending = FALSE;
}

static CxObj *setup_hotkey(CxObj *broker, struct MsgPort *cx_port, const char *popkey) {
    CxObj *filter = CreateCxObj(CX_FILTER, (LONG)popkey, 0);
    if (!filter) return NULL;
    AttachCxObj(filter, CreateCxObj(CX_SEND, (LONG)cx_port, EVT_HOTKEY));
    AttachCxObj(filter, CreateCxObj(CX_TRANSLATE, 0, 0));
    if (CxObjError(filter)) {
        DeleteCxObjAll(filter);
        return NULL;
    }
    AttachCxObj(broker, filter);
    return filter;
}

static McConfig g_cfg;
static McOverlay g_ov;
static McDock g_dock;
static McScreenBar g_scrbar;
static McPrefsMui g_prefs;

/* "Screen bar icons" from either popup menu; kept across reboots. */
static void toggle_screen_bar(void) {
    g_cfg.screenbar_mode = (g_cfg.screenbar_mode == MC_SCRBAR_OFF) ? MC_SCRBAR_ONE : MC_SCRBAR_OFF;
    screenbar_reapply(&g_scrbar);
    prefs_mui_sync_bar(&g_prefs);
    config_save_prefs(&g_cfg, TRUE);
}

/* The Ops icon of the main Dock, from its own menu or the Dock's; kept across reboots. */
static void toggle_ops_icon(void) {
    g_cfg.dock_mc_icon = (BOOL)!g_cfg.dock_mc_icon;
    prefs_mui_set_mcicon(&g_prefs, g_cfg.dock_mc_icon);
    dock_reapply_layout_and_bg(&g_dock, TRUE);
    config_save_prefs(&g_cfg, TRUE);
    win_mgr_set_own_windows(g_ov.win, g_dock.win);
}

static void handle_dock_actions(const McDockActions *act,
                                  BOOL *running,
                                  struct timerequest *timer_req,
                                  BOOL *timer_pending) {
    if (!act) return;
    if (act->quit_app) {
        *running = FALSE;
        return;
    }
    if (act->toggle_mc) {
        if (g_ov.is_open) {
            overlay_close(&g_ov);
        } else {
            dock_set_ops_open(&g_dock, TRUE);
            stop_timer(timer_req, timer_pending);
            overlay_open(&g_ov);
        }
        win_mgr_set_own_windows(g_ov.win, g_dock.win);
    }
    if (act->toggle_bar) toggle_screen_bar();
    if (act->toggle_mc_icon) toggle_ops_icon();
    if (act->restore_dock) {
        docks_restore();
        prefs_mui_rebuild(&g_prefs);
    }
    if (act->new_dock) {
        docks_add();
        prefs_mui_rebuild(&g_prefs);
    }
    if (act->remove_dock_id && docks_confirm_remove(act->remove_dock_id)) {
        prefs_mui_show_dock(&g_prefs, 0);   /* it must not be editing that one */
        docks_remove(act->remove_dock_id);
        prefs_mui_rebuild(&g_prefs);
    }
    if (act->edit_dock_id) {
        prefs_mui_show_dock(&g_prefs, act->edit_dock_id);
        prefs_mui_open(&g_prefs);
    }
    if (act->about) prefs_mui_about();
    if (act->open_prefs) {
        prefs_mui_open(&g_prefs);
    }
}

static void handle_screenbar_actions(const McScreenBarActions *act,
                                       BOOL *running,
                                       struct timerequest *timer_req,
                                       BOOL *timer_pending) {
    if (!act) return;
    if (act->quit_app) {
        *running = FALSE;
        return;
    }
    if (act->toggle_bar) toggle_screen_bar();
    if (act->toggle_plugin >= 0) {
        screenbar_toggle_plugin(&g_scrbar, act->toggle_plugin);
        screenbar_reapply(&g_scrbar);
        prefs_mui_sync_bar(&g_prefs);
        config_save_prefs(&g_cfg, TRUE);
    }
    if (act->toggle_dock) {
        g_cfg.dock_enabled = !g_cfg.dock_enabled;
        dock_reapply_layout_and_bg(&g_dock, TRUE);
        config_save_prefs(&g_cfg, FALSE);
        win_mgr_set_own_windows(g_ov.win, g_dock.win);
    }
    if (act->open_mc) {
        if (act->force_mode >= 0) {
            UBYTE want = (UBYTE)act->force_mode;
            if (g_ov.is_open && g_cfg.mode == want) {
                overlay_close(&g_ov);
            } else {
                g_cfg.mode = want;
                if (g_ov.is_open) overlay_close(&g_ov);
                stop_timer(timer_req, timer_pending);
                overlay_open(&g_ov);
            }
        } else {
            if (g_ov.is_open) {
                overlay_close(&g_ov);
            } else {
                stop_timer(timer_req, timer_pending);
                overlay_open(&g_ov);
            }
        }
        win_mgr_set_own_windows(g_ov.win, g_dock.win);
    }
    if (act->about) prefs_mui_about();
    if (act->open_prefs) {
        prefs_mui_open(&g_prefs);
    }
}

int amiga_main(void) {
    struct Process *me;
    static char preset[256];
    struct WBStartup *wb_msg = NULL;
    struct MsgPort *cx_port = NULL;
    struct MsgPort *reply_port = NULL;
    struct MsgPort *timer_port = NULL;
    struct MsgPort *app_port = NULL;
    struct timerequest *timer_req = NULL;
    BOOL timer_open = FALSE;
    BOOL timer_pending = FALSE;
    ULONG ov_ms;               /* time since Ops last looked at the windows */
    CxObj *broker = NULL;
    CxObj *hotkey_filter = NULL;
    struct NewBroker nb;
    LONG cx_err = 0;
    BOOL running = TRUE;
    BOOL cx_enabled = TRUE;
    BOOL wb_closed = FALSE;
    BOOL wb_reopen_prefs = FALSE;
    int wb_reopen_ticks = 0;
    ULONG bg_ms = 0;
    ULONG quiet_ms = 0;          /* since the mouse or a key was last used */
    ULONG input_seen = 0;
    LONG mouse_seen = -1;
    BOOL calm = FALSE;
    BOOL wp_pending = FALSE;  /* a new backdrop waits for Ops to close */
    ULONG slow_due_ms = TICK_MS;   /* ms until the next full tick while polling fast */
    ULONG last_arm_ms = TICK_MS;
    int rc = 0;

#define cfg g_cfg
#define ov  g_ov
#define dk  g_dock
#define sb  g_scrbar

    {
        volatile ULONG sysbase_addr = 4UL;
        SysBase = *(struct ExecBase **)sysbase_addr;
    }

    memset(&ov, 0, sizeof(ov));
    memset(&dk, 0, sizeof(dk));
    memset(&sb, 0, sizeof(sb));
    win_mgr_init();
    icon_cache_init();

    me = (struct Process *)FindTask(NULL);
    if (me && me->pr_CLI == 0) {
        WaitPort(&me->pr_MsgPort);
        wb_msg = (struct WBStartup *)GetMsg(&me->pr_MsgPort);
    }

    DOSBase       = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 39);
    GfxBase       = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    LayersBase    = OpenLibrary((CONST_STRPTR)"layers.library", 39);
    CxBase        = OpenLibrary((CONST_STRPTR)"commodities.library", 37);
    IconBase      = OpenLibrary((CONST_STRPTR)"icon.library", 37);
    CyberGfxBase  = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 40);
    WorkbenchBase = OpenLibrary((CONST_STRPTR)"workbench.library", 39);
    UtilityBase   = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    mc_locale_init();

    if (!DOSBase || !IntuitionBase || !GfxBase || !LayersBase || !CxBase) {
        rc = 20;
        goto cleanup;
    }

    preset[0] = '\0';
    config_init_defaults(&cfg);
    if (wb_msg) {
        config_load_from_wb(&cfg, wb_msg);
        config_load_prefs(&cfg);
    } else {
        config_load_cli_icon(&cfg);
        config_load_prefs(&cfg);
        config_load_from_cli(&cfg, preset, sizeof(preset));
    }

    /* A preset's icon starts us with the preset file as the second Workbench argument. */
    if (wb_msg && wb_msg->sm_NumArgs > 1 && wb_msg->sm_ArgList[1].wa_Lock) {
        if (!NameFromLock(wb_msg->sm_ArgList[1].wa_Lock, (STRPTR)preset, sizeof(preset)) ||
            !AddPart((STRPTR)preset, (CONST_STRPTR)wb_msg->sm_ArgList[1].wa_Name, sizeof(preset))) {
            preset[0] = '\0';
        }
    }
    if (preset[0] && config_apply_preset(&cfg, preset)) {
        BPTR fh;
        config_save_prefs(&cfg, TRUE);
        /* tells a copy that is already running to read the settings again */
        fh = Open((CONST_STRPTR)APPLY_MARK, MODE_NEWFILE);
        if (fh) Close(fh);
    }

    cx_port = rt_create_port();
    reply_port = CreateMsgPort();
    timer_port = CreateMsgPort();
    app_port = rt_create_port();
    if (!cx_port || !reply_port || !timer_port || !app_port) {
        rc = 20;
        goto cleanup;
    }

    timer_req = (struct timerequest *)CreateIORequest(timer_port, sizeof(struct timerequest));
    if (timer_req) {
        if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)timer_req, 0) == 0) {
            timer_open = TRUE;
            perf_init(timer_req->tr_node.io_Device, &cfg);
        }
    }

    memset(&nb, 0, sizeof(nb));
    nb.nb_Version = NB_VERSION;
    nb.nb_Name    = (STRPTR)"Amigravity";
    nb.nb_Title   = (STRPTR)"Amigravity " MC_VERSION;
    nb.nb_Descr   = (STRPTR)mc_str(MC_MSG_CX_DESCR);
    nb.nb_Unique  = NBU_UNIQUE | NBU_NOTIFY;
    nb.nb_Flags   = COF_SHOW_HIDE;
    nb.nb_Pri     = (BYTE)cfg.priority;
    nb.nb_Port    = cx_port;
    nb.nb_ReservedChannel = 0;

    broker = CxBroker(&nb, &cx_err);
    if (!broker) {
        rc = (cx_err == CBERR_DUP) ? 0 : 20;
        goto cleanup;
    }
    DeleteFile((CONST_STRPTR)APPLY_MARK); /* we are the only copy */

    hotkey_filter = setup_hotkey(broker, cx_port, cfg.popkey);
    if (!hotkey_filter) {
        hotkey_filter = setup_hotkey(broker, cx_port, "f9");
    }

    ActivateCxObj(broker, 1L);
    rmb_trap_install();
    wbwatch_sc_install();
    wbwatch_start();

    overlay_init(&ov, &cfg, reply_port);
    dock_init(&dk, &cfg, app_port, 0, 0, 0);
    docks_init(&cfg);
    screenbar_init(&sb, &cfg);
    prefs_mui_init(&g_prefs, &cfg);
    update_init(wb_msg);
    if (cfg.update_auto) update_check_later();

    if (cfg.dock_enabled && cfg.dock_visibility != MC_DOCK_VIS_AUTOHIDE) {
        dock_open(&dk);
        win_mgr_set_own_windows(ov.win, dk.win);
    }

    docks_open_all();

    if (cfg.screenbar_mode != MC_SCRBAR_OFF) {
        screenbar_open(&sb);
    }

    if (cfg.popup) {
        overlay_open(&ov);
        win_mgr_set_own_windows(ov.win, dk.win);
    }

    if (timer_open && cx_enabled &&
        (cfg.snapshots || dk.is_open || sb.is_open || docks_any_open() ||
         (cfg.dock_enabled && cfg.dock_visibility == MC_DOCK_VIS_AUTOHIDE))) {
        arm_timer(timer_req, &timer_pending,
                  (dk.is_open || sb.is_open || docks_any_open() ||
                   (cfg.dock_enabled && cfg.dock_visibility == MC_DOCK_VIS_AUTOHIDE)) ? TICK_MS : 1000);
    }

    ov_ms = 0;

    while (running) {
        ULONG wait_mask = SIGBREAKF_CTRL_C |
                          (1UL << cx_port->mp_SigBit) |
                          (1UL << reply_port->mp_SigBit) |
                          (1UL << app_port->mp_SigBit);
        ULONG mui_sig = prefs_mui_sigmask(&g_prefs);
        ULONG sigs;

        if (timer_pending) {
            wait_mask |= (1UL << timer_port->mp_SigBit);
        }
        if (ov.is_open && ov.win && ov.win->UserPort) {
            wait_mask |= (1UL << ov.win->UserPort->mp_SigBit);
        }
        if (dk.is_open && dk.win && dk.win->UserPort) {
            wait_mask |= (1UL << dk.win->UserPort->mp_SigBit);
        }
        if (dk.popup.is_open && dk.popup.win && dk.popup.win->UserPort) {
            wait_mask |= (1UL << dk.popup.win->UserPort->mp_SigBit);
        }
        if (dk.sub_open && dk.sub_win && dk.sub_win->UserPort) {
            wait_mask |= (1UL << dk.sub_win->UserPort->mp_SigBit);
        }
        if (dk.tt_win && dk.tt_win->UserPort) {
            wait_mask |= (1UL << dk.tt_win->UserPort->mp_SigBit);
        }
        if (dk.fl_open && dk.fl_win && dk.fl_win->UserPort) {
            wait_mask |= (1UL << dk.fl_win->UserPort->mp_SigBit);
        }
        if (sb.is_open && sb.win && sb.win->UserPort) {
            wait_mask |= (1UL << sb.win->UserPort->mp_SigBit);
        }
        if (sb.popup.is_open && sb.popup.win && sb.popup.win->UserPort) {
            wait_mask |= (1UL << sb.popup.win->UserPort->mp_SigBit);
        }
        wait_mask |= mui_sig;
        wait_mask |= rmb_trap_signal();
        wait_mask |= wbwatch_sc_sigmask();
        wait_mask |= docks_wait_mask();

        wbwatch_sc_set_active(ov.is_open || dk.is_open || dk.edge_win != NULL ||
                              docks_any_open() || sb.is_open || g_prefs.is_open);
        win_mgr_set_listed_window(prefs_mui_get_window(&g_prefs));
        dock_set_ops_open(&dk, ov.is_open); /* however it was opened or closed */
        sigs = Wait(wait_mask);

        if (sigs & wbwatch_sc_sigmask()) {
            BOOL do_cleanup = FALSE, do_setup = FALSE;
            wbwatch_sc_take(sigs, &do_cleanup, &do_setup);
            if (do_cleanup) {
                if (!wb_closed) {
                    wb_closed = TRUE;
                    wb_reopen_prefs = g_prefs.is_open;
                    if (ov.is_open) overlay_close(&ov);
                    if (g_prefs.is_open) prefs_mui_close(&g_prefs);
                    if (sb.is_open) screenbar_close(&sb);
                    docks_close_all();
                    dock_close(&dk);
                    win_mgr_set_own_windows(NULL, NULL);
                    stop_timer(timer_req, &timer_pending);
                    wbwatch_sc_set_active(FALSE);
                }
                wb_reopen_ticks = 12; /* ~2.4s settle before reopening if Setup hook didn't fire */
            } else if (do_setup && wb_closed) {
                wb_reopen_ticks = 0;
                if (wbwatch_wb_is_open()) {
                    wb_closed = FALSE;
                    if (cx_enabled) {
                        if (cfg.dock_enabled && cfg.dock_visibility != MC_DOCK_VIS_AUTOHIDE) {
                            dock_open(&dk);
                        }
                        docks_open_all();
                        if (cfg.screenbar_mode != MC_SCRBAR_OFF) {
                            screenbar_open(&sb);
                        }
                        if (wb_reopen_prefs) {
                            prefs_mui_open(&g_prefs);
                            wb_reopen_prefs = FALSE;
                        }
                        win_mgr_set_own_windows(ov.win, dk.win);
                    }
                } else {
                    wb_reopen_ticks = 2;
                }
            }
        }

        if (sigs & SIGBREAKF_CTRL_C) {
            running = FALSE;
        }

        if (sigs & (1UL << reply_port->mp_SigBit)) {
            win_mgr_drain_replies(reply_port);
        }

        if (sigs & (1UL << app_port->mp_SigBit)) {
            dock_handle_app_messages(&dk);
            win_mgr_set_own_windows(ov.win, dk.win);
        }

        if (g_prefs.is_open && ((sigs & mui_sig) || mui_sig == 0)) {
            McPrefsResult pres;
            prefs_mui_handle(&g_prefs, sigs & mui_sig, &pres);
            if (pres.quit) running = FALSE;
            if (pres.popkey_changed && hotkey_filter) {
                RemoveCxObj(hotkey_filter);
                DeleteCxObjAll(hotkey_filter);
                hotkey_filter = setup_hotkey(broker, cx_port, cfg.popkey);
                if (!hotkey_filter) hotkey_filter = setup_hotkey(broker, cx_port, "f9");
            }
            if (pres.preview_changed) {
                dock_reapply_layout_and_bg(&dk, TRUE);
                screenbar_reapply(&sb);
                docks_reapply();
                if (docks_next_id(0)) {
                    /* a Dock opened again must not end up over the settings window */
                    struct Window *pw = prefs_mui_get_window(&g_prefs);
                    if (pw) WindowToFront(pw);
                }
                win_mgr_set_own_windows(ov.win, dk.win);
            } else if (pres.closed && pres.applied) {
                dock_reapply_layout_and_bg(&dk, TRUE);
                screenbar_reapply(&sb);
                docks_reapply();
                win_mgr_set_own_windows(ov.win, dk.win);
            } else if (pres.closed && !pres.applied) {
                dock_reapply_layout_and_bg(&dk, TRUE);
                screenbar_reapply(&sb);
                docks_reapply();
                win_mgr_set_own_windows(ov.win, dk.win);
            }
        }

        if (ov.is_open && ov.win && ov.win->UserPort &&
            (sigs & (1UL << ov.win->UserPort->mp_SigBit))) {
            BOOL dock_changed = FALSE;
            overlay_handle_events(&ov, &dock_changed);
            if (dock_changed) {
                dock_reapply_layout_and_bg(&dk, TRUE);
            }
            win_mgr_set_own_windows(ov.win, dk.win);
        }

        if (dk.popup.is_open && dk.popup.win && dk.popup.win->UserPort &&
            (sigs & (1UL << dk.popup.win->UserPort->mp_SigBit))) {
            McDockActions act;
            dock_handle_popup_events(&dk, &act);
            win_mgr_set_own_windows(ov.win, dk.win);
            handle_dock_actions(&act, &running, timer_req, &timer_pending);
        }

        if (dk.sub_open && dk.sub_win && dk.sub_win->UserPort &&
            (sigs & (1UL << dk.sub_win->UserPort->mp_SigBit))) {
            dock_handle_subdock_events(&dk);
        }

        if (dk.fl_open && dk.fl_win && dk.fl_win->UserPort &&
            (sigs & (1UL << dk.fl_win->UserPort->mp_SigBit))) {
            dock_handle_folder_events(&dk);
        }

        if (dk.tt_win && dk.tt_win->UserPort &&
            (sigs & (1UL << dk.tt_win->UserPort->mp_SigBit))) {
            dock_handle_tooltip_events(&dk);
            win_mgr_set_own_windows(ov.win, dk.win);
        }

        if (dk.is_open && dk.win && dk.win->UserPort &&
            (sigs & (1UL << dk.win->UserPort->mp_SigBit))) {
            McDockActions act;
            dock_handle_events(&dk, &act);
            win_mgr_set_own_windows(ov.win, dk.win);
            handle_dock_actions(&act, &running, timer_req, &timer_pending);
        }

        {
            McDockActions act;
            docks_handle(sigs, &act);
            handle_dock_actions(&act, &running, timer_req, &timer_pending);
        }

        if (calm && (sigs & rmb_trap_signal())) {
            /* somebody is there again: do not wait for the end of the long pause */
            stop_timer(timer_req, &timer_pending);
            SetSignal(0, 1UL << timer_port->mp_SigBit);
            sigs &= ~(1UL << timer_port->mp_SigBit);
            calm = FALSE;
            quiet_ms = 0;
        }

        if (sigs & rmb_trap_signal()) {
            docks_handle_rmb();
            dock_handle_rmb(&dk);
            screenbar_handle_rmb(&sb);
            win_mgr_set_own_windows(ov.win, dk.win);
        }

        if (sb.popup.is_open && sb.popup.win && sb.popup.win->UserPort &&
            (sigs & (1UL << sb.popup.win->UserPort->mp_SigBit))) {
            McScreenBarActions sact;
            screenbar_handle_popup_events(&sb, &sact);
            handle_screenbar_actions(&sact, &running, timer_req, &timer_pending);
        }

        if (sb.is_open && sb.win && sb.win->UserPort &&
            (sigs & (1UL << sb.win->UserPort->mp_SigBit))) {
            McScreenBarActions sact;
            screenbar_handle_events(&sb, &sact);
            handle_screenbar_actions(&sact, &running, timer_req, &timer_pending);
        }

        if (sigs & (1UL << cx_port->mp_SigBit)) {
            CxMsg *cmsg;
            while ((cmsg = (CxMsg *)GetMsg(cx_port)) != NULL) {
                ULONG msgid = CxMsgID(cmsg);
                ULONG msgtype = CxMsgType(cmsg);
                ReplyMsg((struct Message *)cmsg);

                if (msgtype == CXM_IEVENT) {
                    if (msgid == EVT_HOTKEY && cx_enabled) {
                        if (ov.is_open) {
                            overlay_close(&ov);
                        } else {
                            stop_timer(timer_req, &timer_pending);
                            overlay_open(&ov);
                        }
                        win_mgr_set_own_windows(ov.win, dk.win);
                    }
                } else if (msgtype == CXM_COMMAND) {
                    switch (msgid) {
                        case CXCMD_DISABLE:
                            cx_enabled = FALSE;
                            ActivateCxObj(broker, 0L);
                            if (ov.is_open) overlay_close(&ov);
                            if (g_prefs.is_open) prefs_mui_close(&g_prefs);
                            if (dk.is_open) dock_close(&dk);
                            docks_close_all();
                            if (sb.is_open) screenbar_close(&sb);
                            win_mgr_set_own_windows(NULL, NULL);
                            stop_timer(timer_req, &timer_pending);
                            break;
                        case CXCMD_ENABLE:
                            cx_enabled = TRUE;
                            ActivateCxObj(broker, 1L);
                            if (!wb_closed) {
                                if (cfg.dock_enabled && cfg.dock_visibility != MC_DOCK_VIS_AUTOHIDE && !dk.is_open) {
                                    dock_open(&dk);
                                    win_mgr_set_own_windows(ov.win, dk.win);
                                }
                                docks_open_all();
                                if (cfg.screenbar_mode != MC_SCRBAR_OFF && !sb.is_open) {
                                    screenbar_open(&sb);
                                }
                            }
                            break;
                        case CXCMD_UNIQUE:
                            if (wb_closed) break;
                            if (DeleteFile((CONST_STRPTR)APPLY_MARK)) {
                                /* started again from a preset: take over what it saved */
                                char old_key[sizeof(cfg.popkey)];
                                if (g_prefs.is_open) prefs_mui_close(&g_prefs);
                                rt_strncpy(old_key, cfg.popkey, sizeof(old_key));
                                config_load_prefs(&cfg);
                                if (hotkey_filter && rt_strcmp(old_key, cfg.popkey) != 0) {
                                    RemoveCxObj(hotkey_filter);
                                    DeleteCxObjAll(hotkey_filter);
                                    hotkey_filter = setup_hotkey(broker, cx_port, cfg.popkey);
                                    if (!hotkey_filter) hotkey_filter = setup_hotkey(broker, cx_port, "f9");
                                }
                                dock_reapply_layout_and_bg(&dk, TRUE);
                                screenbar_reapply(&sb);
                                docks_reapply();
                                win_mgr_set_own_windows(ov.win, dk.win);
                                break;
                            }
                            prefs_mui_open(&g_prefs);
                            break;
                        case CXCMD_APPEAR:
                            prefs_mui_open(&g_prefs);
                            break;
                        case CXCMD_DISAPPEAR:
                            if (g_prefs.is_open) prefs_mui_close(&g_prefs);
                            if (ov.is_open) overlay_close(&ov);
                            win_mgr_set_own_windows(ov.win, dk.win);
                            break;
                        case CXCMD_KILL:
                            running = FALSE;
                            break;
                    }
                }
            }
        }

        if (timer_pending && (sigs & (1UL << timer_port->mp_SigBit))) {
            BOOL do_full = TRUE;
            ULONG passed = (last_arm_ms < TICK_MS) ? TICK_MS : last_arm_ms;   /* since the last full tick */
            ULONG t0 = perf_now();
            GetMsg(timer_port);
            timer_pending = FALSE;
            {
                ULONG now, lock;
                LONG mouse = -1;
                BOOL counted = rmb_trap_input(&now);
                lock = LockIBase(0);
                if (IntuitionBase->FirstScreen) {
                    mouse = ((LONG)IntuitionBase->FirstScreen->MouseX << 16) | (UWORD)IntuitionBase->FirstScreen->MouseY;
                }
                UnlockIBase(lock);
                if (!counted || now != input_seen || mouse != mouse_seen) quiet_ms = 0;
                else if (quiet_ms < CALM_AFTER_MS) quiet_ms += last_arm_ms;
                input_seen = now;
                mouse_seen = mouse;
            }
            if (last_arm_ms < TICK_MS) {
                /* quick poll: the full tick only once 100 ms have passed since the last one */
                slow_due_ms = (slow_due_ms > last_arm_ms) ? (ULONG)(slow_due_ms - last_arm_ms) : 0;
                if (slow_due_ms > 0) {
                    do_full = FALSE;
                    if (running && cx_enabled && !ov.is_open && !win_mgr_layers_busy()) {
                        dock_fast_hover(&dk);
                        docks_fast_hover();
                    }
                }
            }
            if (running && cx_enabled && !wb_closed && !ov.is_open &&
                (dock_wants_live(&dk) || docks_wants_live()) && !win_mgr_layers_busy()) {
                dock_live(&dk, last_arm_ms);
                docks_live(last_arm_ms);
            }
            if (do_full) slow_due_ms = TICK_MS;
            if (do_full) item_reap();
            if (do_full && running && cx_enabled && ov.is_open) {
                /* the timer runs at 100 ms with a Dock or screen bar, else at 1 s */
                ov_ms += passed;
                if (ov_ms >= 1000) {
                    ov_ms = 0;
                    overlay_tick(&ov);
                }
            }
            if (do_full && running && cx_enabled && wb_closed) {
                if (wb_reopen_ticks > 0) wb_reopen_ticks--;
                if (wb_reopen_ticks == 0) {
                    if (wbwatch_wb_is_open()) {
                        wb_closed = FALSE;
                        if (cfg.dock_enabled && cfg.dock_visibility != MC_DOCK_VIS_AUTOHIDE) {
                            dock_open(&dk);
                        }
                        docks_open_all();
                        if (cfg.screenbar_mode != MC_SCRBAR_OFF) {
                            screenbar_open(&sb);
                        }
                        if (wb_reopen_prefs) {
                            prefs_mui_open(&g_prefs);
                            wb_reopen_prefs = FALSE;
                        }
                        win_mgr_set_own_windows(ov.win, dk.win);
                    } else {
                        wb_reopen_ticks = 2; /* keep waiting until WB finishes reopening */
                    }
                }
            }
            if (do_full && running && cx_enabled && !wb_closed && win_mgr_layers_busy()) {
                /* An icon is being dragged: only the drop marker, nothing that waits
                 * for the layers, or the Dock stands still until the drop. */
                if (dk.is_open) dock_tick(&dk, ov.is_open ? ov.win : NULL, prefs_mui_get_window(&g_prefs));
                docks_tick(ov.is_open ? ov.win : NULL, prefs_mui_get_window(&g_prefs), FALSE);
            } else if (do_full && running && cx_enabled && !wb_closed) {
                if (wbwatch_tick()) wp_pending = TRUE;
                if (wp_pending && !ov.is_open) {
                    wp_pending = FALSE;
                    dock_backdrop_changed(&dk);
                    docks_backdrop_changed();
                    win_mgr_set_own_windows(ov.win, dk.win);
                }
                if (dk.is_open || (cfg.dock_enabled && cfg.dock_visibility == MC_DOCK_VIS_AUTOHIDE)) {
                    dock_tick(&dk, ov.is_open ? ov.win : NULL, prefs_mui_get_window(&g_prefs));
                    win_mgr_set_own_windows(ov.win, dk.win);
                }
                docks_tick(ov.is_open ? ov.win : NULL, prefs_mui_get_window(&g_prefs), bg_ms + passed >= 1000);
                if (cfg.screenbar_mode != MC_SCRBAR_OFF || sb.is_open) {
                    screenbar_tick(&sb, ov.is_open ? ov.win : NULL, prefs_mui_get_window(&g_prefs));
                }
                bg_ms += passed;
                if (bg_ms >= 1000) {
                    bg_ms = 0;
                    if (cfg.snapshots && !ov.is_open) {
                        win_mgr_capture_active((BOOL)(quiet_ms >= CALM_AFTER_MS));
                    }
                    if (dk.is_open) {
                        dock_refresh_if_changed(&dk, FALSE);
                        win_mgr_set_own_windows(ov.win, dk.win);
                    }
                }
            }
            if (do_full) {
                perf_end(PERF_TICK, t0);
                perf_tick();
            }
        }

        if (running && timer_open && cx_enabled && wb_closed && !timer_pending) {
            arm_timer(timer_req, &timer_pending, 200UL);
            last_arm_ms = 200UL;
        } else if (running && timer_open && cx_enabled && !wb_closed && !timer_pending &&
            ((cfg.snapshots && !ov.is_open) || (cfg.ops_refresh && ov.is_open) ||
             dk.is_open || sb.is_open || docks_any_open() ||
             (cfg.dock_enabled && cfg.dock_visibility == MC_DOCK_VIS_AUTOHIDE))) {
            ULONG next_ms = (dk.is_open || sb.is_open || docks_any_open() ||
                             (cfg.dock_enabled && cfg.dock_visibility == MC_DOCK_VIS_AUTOHIDE)) ? TICK_MS : 1000;
            calm = (BOOL)(quiet_ms >= CALM_AFTER_MS && !ov.is_open && !g_prefs.is_open && !wp_pending &&
                          !sb.popup.is_open && !rmb_trap_lmb_down() && dock_calm(&dk) && docks_calm());
            if (calm) {
                if (next_ms < CALM_MS) next_ms = CALM_MS;
            } else if (!ov.is_open && ((dock_wants_fast_poll(&dk) && dock_pointer_near(&dk)) ||
                                       docks_wants_fast_poll())) {
                next_ms = FAST_MS;
            }
            if (!ov.is_open && (dock_wants_live(&dk) || docks_wants_live())) {
                /* a moving picture: when it asked to be called */
                ULONG live = dock_live_next_ms(&dk), other = docks_live_next_ms();
                if (other < live) live = other;
                if (live < FAST_MS) live = FAST_MS;
                if (live < next_ms) next_ms = live;
            }
            rmb_trap_wake_me(calm);
            arm_timer(timer_req, &timer_pending, next_ms);
            last_arm_ms = next_ms;
        }
    }

cleanup:
    update_shutdown();
    win_mgr_set_own_windows(NULL, NULL);
    prefs_mui_shutdown(&g_prefs);
    wbwatch_sc_remove();
    rmb_trap_remove();
    screenbar_shutdown(&sb);
    docks_shutdown();
    dock_shutdown(&dk);
    overlay_shutdown(&ov);
    icon_cache_shutdown();
    win_mgr_shutdown();
    item_cleanup();
    mc_locale_shutdown();

    if (timer_open) {
        perf_exit();
        stop_timer(timer_req, &timer_pending);
        CloseDevice((struct IORequest *)timer_req);
    }
    if (timer_req) DeleteIORequest((struct IORequest *)timer_req);
    if (timer_port) DeleteMsgPort(timer_port);
    if (broker) {
        CxMsg *cmsg;
        DeleteCxObjAll(broker);
        while ((cmsg = (CxMsg *)GetMsg(cx_port)) != NULL) {
            ReplyMsg((struct Message *)cmsg);
        }
    }
    if (app_port) rt_delete_port(app_port);
    if (cx_port) rt_delete_port(cx_port);
    if (reply_port) {
        win_mgr_drain_replies(reply_port);
        DeleteMsgPort(reply_port);
    }

    if (MUIMasterBase) CloseLibrary(MUIMasterBase);
    if (AslBase)       CloseLibrary(AslBase);
    if (DataTypesBase) CloseLibrary(DataTypesBase);
    if (UtilityBase)   CloseLibrary(UtilityBase);
    if (WorkbenchBase) CloseLibrary(WorkbenchBase);
    if (CyberGfxBase)  CloseLibrary(CyberGfxBase);
    if (IconBase)      CloseLibrary(IconBase);
    if (CxBase)        CloseLibrary(CxBase);
    if (LayersBase)    CloseLibrary(LayersBase);
    if (GfxBase)       CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    update_restart();
    if (DOSBase)       CloseLibrary((struct Library *)DOSBase);

    if (wb_msg) {
        Forbid();
        ReplyMsg((struct Message *)wb_msg);
    }
    return rc;
}
