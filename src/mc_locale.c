#include "mc_locale.h"
#include "amiga_rt.h"

#include <proto/exec.h>
#include <proto/locale.h>
#include <libraries/locale.h>
#include <utility/tagitem.h>

extern struct ExecBase *SysBase;
struct LocaleBase *LocaleBase = NULL;

static struct Locale *g_locale = NULL;
static struct Catalog *g_catalog = NULL;
static BOOL g_is_amigapl = FALSE;

/*
 * Built-in English strings (default language: english).
 * Translations are loaded from PROGDIR:Catalogs/<lang>/Amigravity.catalog
 * or LOCALE:Catalogs/<lang>/Amigravity.catalog.
 */
static const char *const g_en_strings[MC_MSG_COUNT] = {
    "Amigravity - Preferences", /* MC_MSG_PREFS_TITLE */
    "Dock", /* MC_MSG_TAB_GENERAL */
    "Look", /* MC_MSG_TAB_LOOK */
    "Ops & Bar", /* MC_MSG_TAB_MC */
    "Position & behavior", /* MC_MSG_GRP_LAYOUT */
    "Windows & apps", /* MC_MSG_GRP_BEHAVIOR */
    "Background & frame", /* MC_MSG_GRP_BG */
    "Icon labels", /* MC_MSG_GRP_LABELS */
    "Window overview (Ops)", /* MC_MSG_GRP_MC */
    "Icons (macOS)", /* MC_MSG_STYLE_MACOS */
    "Taskbar (Windows)", /* MC_MSG_STYLE_TASKBAR */
    "Bottom edge", /* MC_MSG_POS_BOTTOM */
    "Right edge", /* MC_MSG_POS_RIGHT */
    "Left edge", /* MC_MSG_POS_LEFT */
    "Center", /* MC_MSG_ALIGN_CENTER */
    "Start (Left/Top)", /* MC_MSG_ALIGN_START */
    "End (Right/Bottom)", /* MC_MSG_ALIGN_END */
    "Small (24 px)", /* MC_MSG_ICON_SMALL */
    "Medium (36 px)", /* MC_MSG_ICON_MED */
    "Large (48 px)", /* MC_MSG_ICON_LARGE */
    "Thumbnails", /* MC_MSG_MODE_THUMB */
    "Screen map", /* MC_MSG_MODE_OVER */
    "Auto (RTG glass / WB gray)", /* MC_MSG_BG_AUTO */
    "Transparent (RTG)", /* MC_MSG_BG_TRANS */
    "Gray (Workbench)", /* MC_MSG_BG_GRAY */
    "Dark", /* MC_MSG_BG_DARK */
    "Custom color", /* MC_MSG_BG_CUSTOM */
    "Wallpaper (image)", /* MC_MSG_BG_WALLPAPER */
    "macOS rounded (frame)", /* MC_MSG_FRAME_MACOS */
    "AmigaOS 3D (classic)", /* MC_MSG_FRAME_AMIGA3D */
    "Amiga rounded 3D", /* MC_MSG_FRAME_ROUND3D */
    "MagicWB / MUI double", /* MC_MSG_FRAME_MUI */
    "Frameless (rounded)", /* MC_MSG_FRAME_NONE */
    "Automatic (contrast)", /* MC_MSG_LBL_AUTO */
    "Custom color", /* MC_MSG_LBL_CUSTOM */
    "Dock enabled:", /* MC_MSG_LBL_DOCK_ON */
    "Bar style:", /* MC_MSG_LBL_STYLE */
    "Position:", /* MC_MSG_LBL_POS */
    "Alignment:", /* MC_MSG_LBL_ALIGN */
    "Icon size:", /* MC_MSG_LBL_ICON_SZ */
    "Frame padding (px):", /* MC_MSG_LBL_PADDING */
    "Transparent icon bg:", /* MC_MSG_LBL_TRANS_ICONS */
    "Show labels:", /* MC_MSG_LBL_SHOW_LABELS */
    "Hover tooltip:", /* MC_MSG_LBL_TOOLTIP */
    "Hover window preview:", /* MC_MSG_LBL_HOVER_PREV */
    "Off", /* MC_MSG_HOVER_OFF */
    "Taskbar only", /* MC_MSG_HOVER_TASKBAR */
    "Dock & Taskbar", /* MC_MSG_HOVER_BOTH */
    "Group app windows:", /* MC_MSG_LBL_GROUP_WINS */
    "Dock visibility:", /* MC_MSG_LBL_EDGE_RAISE */
    "Normal (behind windows)", /* MC_MSG_VIS_NORMAL */
    "Raise at edge", /* MC_MSG_VIS_EDGE */
    "Always on top", /* MC_MSG_VIS_TOP */
    "Auto-hide (macOS style)", /* MC_MSG_VIS_AUTOHIDE */
    "Background type:", /* MC_MSG_LBL_BG_TYPE */
    "Corners & frame:", /* MC_MSG_LBL_FRAME */
    "Opacity / tint (%):", /* MC_MSG_LBL_OPACITY */
    "Glass / tint color:", /* MC_MSG_LBL_GLASS_COLOR */
    "Wallpaper (image):", /* MC_MSG_LBL_WALLPAPER */
    "Color mode:", /* MC_MSG_LBL_COLOR_MODE */
    "Custom color:", /* MC_MSG_LBL_CUSTOM_COLOR */
    "Label shadow:", /* MC_MSG_LBL_SHADOW */
    "Shadow color:", /* MC_MSG_LBL_SHADOW_COLOR */
    "Ops icon in Dock:", /* MC_MSG_LBL_MC_ICON */
    "Hotkey:", /* MC_MSG_LBL_HOTKEY */
    "Default view:", /* MC_MSG_LBL_DEF_VIEW */
    "Top screenbar (WB):", /* MC_MSG_LBL_SCRBAR */
    "Right offset (px):", /* MC_MSG_LBL_SCRBAR_OFF */
    "Off", /* MC_MSG_SCRBAR_OFF */
    "1 icon (Ops)", /* MC_MSG_SCRBAR_ONE */
    "2 icons (thumbs & map)", /* MC_MSG_SCRBAR_TWO */
    "Changes apply live on screen.\n\"Cancel\" restores previous settings.", /* MC_MSG_PREFS_HINT */
    "Pick...", /* MC_MSG_BTN_PICK */
    "Clear", /* MC_MSG_BTN_CLEAR */
    "_Save", /* MC_MSG_BTN_SAVE */
    "_Use", /* MC_MSG_BTN_USE */
    "_Cancel", /* MC_MSG_BTN_CANCEL */
    "OK", /* MC_MSG_BTN_OK */
    "Defaults", /* MC_MSG_BTN_RESET_DEFAULT */
    "Choose Dock wallpaper", /* MC_MSG_REQ_WALLPAPER */
    "muimaster.library v11+ not found.\nPreferences window requires MUI 3.8+.", /* MC_MSG_REQ_MUI_MISSING */
    "Dock glass / bg color", /* MC_MSG_POP_COLOR_BG */
    "Icon label color", /* MC_MSG_POP_COLOR_LBL */
    "Label shadow color", /* MC_MSG_POP_COLOR_SHD */
    "Open Ops", /* MC_MSG_PM_OPEN_MC */
    "Move icon...", /* MC_MSG_PM_MOVE_ICON */
    "Move icon...", /* MC_MSG_PM_MOVE_ICON_K */
    "Open / Close", /* MC_MSG_PM_OPEN_CLOSE */
    "Rename...", /* MC_MSG_PM_RENAME_GROUP */
    "Choose icon...", /* MC_MSG_PM_PICK_GROUP_ICON */
    "Group background...", /* MC_MSG_PM_SUBDOCK_BG */
    "Remove SubDock", /* MC_MSG_PM_DEL_SUBDOCK */
    "To front", /* MC_MSG_PM_TO_FRONT */
    "Launch", /* MC_MSG_PM_LAUNCH */
    "To back", /* MC_MSG_PM_MINIMIZE */
    "Icon information...", /* MC_MSG_PM_INFO */
    "Remove from Dock", /* MC_MSG_PM_REMOVE_DOCK */
    "Keep in Dock", /* MC_MSG_PM_KEEP_DOCK */
    "Show interface", /* MC_MSG_PM_CX_SHOW */
    "Hide interface", /* MC_MSG_PM_CX_HIDE */
    "Commodity: Active", /* MC_MSG_PM_CX_ACTIVE */
    "Remove Commodity", /* MC_MSG_PM_CX_KILL */
    "Preferences... (MUI)", /* MC_MSG_PM_PREFS */
    "Add SubDock", /* MC_MSG_PM_ADD_SUBDOCK */
    "Style: Taskbar", /* MC_MSG_PM_STYLE_TASKBAR */
    "Style: Icons (macOS)", /* MC_MSG_PM_STYLE_MACOS */
    "Position: Right edge", /* MC_MSG_PM_POS_RIGHT */
    "Position: Left edge", /* MC_MSG_PM_POS_LEFT */
    "Position: Bottom edge", /* MC_MSG_PM_POS_BOTTOM */
    "Group app windows", /* MC_MSG_PM_GROUP_WINS */
    "Mode: Raise at edge", /* MC_MSG_PM_EDGE_RAISE */
    "Mode: Normal", /* MC_MSG_PM_VIS_NORMAL */
    "Mode: Always on top", /* MC_MSG_PM_VIS_TOP */
    "Mode: Auto-hide", /* MC_MSG_PM_VIS_AUTOHIDE */
    "Show icon labels", /* MC_MSG_PM_SHOW_LABELS */
    "Hover tooltip", /* MC_MSG_PM_TOOLTIP */
    "Hide Dock", /* MC_MSG_PM_HIDE_DOCK */
    "Refresh Dock background", /* MC_MSG_PM_REFRESH_BG */
    "Quit Amigravity", /* MC_MSG_PM_QUIT */
    "View: Thumbnails", /* MC_MSG_PM_SB_EXPOSE */
    "View: Screen map", /* MC_MSG_PM_SB_OVERVIEW */
    "Show Dock", /* MC_MSG_PM_SHOW_DOCK */
    "Drop icons (RMB = menu)", /* MC_MSG_DOCK_DROP_HINT */
    "Drop", /* MC_MSG_DOCK_DROP_SHORT */
    "Drop WB icons here", /* MC_MSG_SUBDOCK_DROP_HINT */
    "Rename group", /* MC_MSG_DLG_RENAME_TITLE */
    "Group name:", /* MC_MSG_DLG_RENAME_LBL */
    "Choose group icon (.info)", /* MC_MSG_REQ_GROUP_ICON */
    "Choose program to add to Dock", /* MC_MSG_REQ_PIN_PROGRAM */
    "SubDock background", /* MC_MSG_DLG_SUBBG_TITLE */
    "Inherit from Dock (default)", /* MC_MSG_SUBBG_INHERIT */
    "(Covered - click to reveal)", /* MC_MSG_OV_COVERED_HINT */
    "No open windows match the filter.", /* MC_MSG_OV_NO_FILTER_WINS */
    "No open windows.", /* MC_MSG_OV_NO_WINS */
    "Minimap: ", /* MC_MSG_OV_MINIMAP_PREFIX */
    "Screen minimap", /* MC_MSG_OV_MINIMAP_TITLE */
    "Refresh", /* MC_MSG_OV_BTN_REFRESH */
    "Screen: Current", /* MC_MSG_OV_SCR_CURRENT */
    "Screen: All", /* MC_MSG_OV_SCR_ALL */
    "Dock: Off", /* MC_MSG_OV_DOCK_OFF */
    "Dock: Bottom", /* MC_MSG_OV_DOCK_BOTTOM */
    "Dock: Left", /* MC_MSG_OV_DOCK_LEFT */
    "Dock: Right", /* MC_MSG_OV_DOCK_RIGHT */
    "Mode 1: Thumbnails (Tab)", /* MC_MSG_OV_MODE_THUMB */
    "Mode 2: Screen map (Tab)", /* MC_MSG_OV_MODE_OVER */
    "Windows (", /* MC_MSG_OV_WINS_PREFIX */
    "Search (type window title)...", /* MC_MSG_OV_SEARCH_HINT */
    "Switch", /* MC_MSG_OV_ACT_SWITCH */
    "Left 1/2", /* MC_MSG_OV_ACT_LEFT */
    "Right 1/2", /* MC_MSG_OV_ACT_RIGHT */
    "Max", /* MC_MSG_OV_ACT_MAX */
    "Center", /* MC_MSG_OV_ACT_CENTER */
    "Close window", /* MC_MSG_OV_ACT_CLOSE */
    "Dock & window overview", /* MC_MSG_CX_DESCR */
    "Preview & tooltip colors", /* MC_MSG_GRP_PREVIEW */
    "System (gray)", /* MC_MSG_PV_SYSTEM */
    "Bg / text / selected:", /* MC_MSG_LBL_PV_COLORS */
    "Preview background", /* MC_MSG_POP_PV_BG */
    "Preview text", /* MC_MSG_POP_PV_TEXT */
    "Selected window color", /* MC_MSG_POP_PV_HI */
    "Iconify", /* MC_MSG_PM_ICONIFY */
    "Quit program", /* MC_MSG_PM_END */
    "Close windows", /* MC_MSG_PM_CLOSE_WINS */
    "Restore", /* MC_MSG_PM_RESTORE */
    "Preview shows:", /* MC_MSG_LBL_PV_STYLE */
    "Window thumbnails", /* MC_MSG_PV_STYLE_THUMBS */
    "Titles only", /* MC_MSG_PV_STYLE_LIST */
    "Slide speed:", /* MC_MSG_LBL_SLIDE */
    "Slow", /* MC_MSG_SLIDE_SLOW */
    "Normal", /* MC_MSG_SLIDE_NORMAL */
    "Fast", /* MC_MSG_SLIDE_FAST */
    "No animation", /* MC_MSG_SLIDE_NONE */
    "Dots, separator & highlight", /* MC_MSG_GRP_DOTS */
    "Dot style:", /* MC_MSG_LBL_DOT_STYLE */
    "Round", /* MC_MSG_DOT_ROUND */
    "Square", /* MC_MSG_DOT_SQUARE */
    "Bars", /* MC_MSG_DOT_BAR */
    "No dots", /* MC_MSG_DOT_NONE */
    "Dot colors:", /* MC_MSG_LBL_DOT_COLORS */
    "Dot color - active app", /* MC_MSG_POP_DOT_ACT */
    "Dot color - running app", /* MC_MSG_POP_DOT_RUN */
    "Separator:", /* MC_MSG_LBL_SEP_STYLE */
    "3D bevel", /* MC_MSG_SEP_BEVEL */
    "Thin line", /* MC_MSG_SEP_LINE */
    "Dotted", /* MC_MSG_SEP_DOTS */
    "Gap only", /* MC_MSG_SEP_NONE */
    "Show as list", /* MC_MSG_PM_FOLDER_LIST */
    "Open in Workbench", /* MC_MSG_FL_OPEN_WB */
    "More... (open folder)", /* MC_MSG_FL_MORE */
    "(empty)", /* MC_MSG_FL_EMPTY */
    "Menu opacity (%):", /* MC_MSG_LBL_MENU_OPACITY */
    "Second icon image:", /* MC_MSG_LBL_RUN_ICON */
    "Never show", /* MC_MSG_RUN_ICON_NONE */
    "Running programs", /* MC_MSG_RUN_ICON_RUNNING */
    "Active program only", /* MC_MSG_RUN_ICON_ACTIVE */
    "Preset:", /* MC_MSG_LBL_PRESET */
    "Save _As", /* MC_MSG_PRESET_SAVE */
    "Active highlight:", /* MC_MSG_LBL_HILITE */
    "Rounded rectangle", /* MC_MSG_HILITE_ROUND */
    "Rectangle", /* MC_MSG_HILITE_SQUARE */
    "No highlight", /* MC_MSG_HILITE_NONE */
    "Double bevel (AmiDock)", /* MC_MSG_SEP_AMIDOCK */
    "3D bar (ToolManager)", /* MC_MSG_SEP_TOOLMAN */
    "Custom image", /* MC_MSG_SEP_IMAGE */
    "Separator image:", /* MC_MSG_LBL_SEP_IMAGE */
    "Choose separator image", /* MC_MSG_REQ_SEPIMG */
    "Tile padding (px):", /* MC_MSG_LBL_TILE_PAD */
    "Project", /* MC_MSG_MENU_PROJECT */
    "Hide window", /* MC_MSG_MENU_HIDE */
    "Quit Amigravity", /* MC_MSG_MENU_QUIT */
    "Edit", /* MC_MSG_MENU_EDIT */
    "Reset to defaults", /* MC_MSG_MENU_DEFAULTS */
    "Last saved", /* MC_MSG_MENU_LASTSAVED */
    "Restore", /* MC_MSG_MENU_RESTORE */
    "Clock on bar:", /* MC_MSG_LBL_BAR_CLOCK */
    "Free RAM on bar:", /* MC_MSG_LBL_BAR_MEMORY */
    "Clock on bar", /* MC_MSG_PM_BAR_CLOCK */
    "Free RAM on bar", /* MC_MSG_PM_BAR_MEMORY */
    "Hide bar icons", /* MC_MSG_PM_HIDE_BAR */
    "Show bar icons", /* MC_MSG_PM_BAR_ICONS */
    "Always group app windows", /* MC_MSG_PM_APP_GROUP */
    "Never group app windows", /* MC_MSG_PM_APP_SPLIT */
    "Auto-refresh Ops:", /* MC_MSG_LBL_OPS_REFRESH */
    "Open windows in Dock:", /* MC_MSG_LBL_DOCK_WINS */
    "All programs", /* MC_MSG_WINS_ALL */
    "Pinned only", /* MC_MSG_WINS_PINNED */
    "Don't show", /* MC_MSG_WINS_NONE */
    "Action", /* MC_MSG_PM_ACTION */
    "Item settings...", /* MC_MSG_PM_EDIT_ITEM */
    "Add program...", /* MC_MSG_PM_ADD_PROGRAM */
    "New Dock", /* MC_MSG_PM_NEW_DOCK */
    "This Dock settings...", /* MC_MSG_PM_EDIT_DOCK */
    "Move Dock", /* MC_MSG_PM_MOVE_DOCK */
    "Remove this Dock", /* MC_MSG_PM_REMOVE_THIS_DOCK */
    "Remove \"%s\" with all its items?\nIt can be restored later from the Dock menu.", /* MC_MSG_REQ_REMOVE_DOCK */
    "Remove|Cancel", /* MC_MSG_REQ_REMOVE_GADS */
    "Dock item: ", /* MC_MSG_IT_TITLE */
    "Label:", /* MC_MSG_IT_LABEL */
    "Program (left click):", /* MC_MSG_IT_PROGRAM */
    "Custom icon:", /* MC_MSG_IT_ICON */
    "Middle button:", /* MC_MSG_IT_MIDDLE */
    "Extra menu entry:", /* MC_MSG_IT_MENU_NAME */
    "Command of that entry:", /* MC_MSG_IT_MENU_CMD */
    "Command ({} = files):", /* MC_MSG_IT_DROP_CMD */
    "Dropped file:", /* MC_MSG_IT_DROP */
    "Add to Dock", /* MC_MSG_IT_DROP_ADD */
    "Open with this app", /* MC_MSG_IT_DROP_OPEN */
    "Run command", /* MC_MSG_IT_DROP_RUN */
    "Orientation:", /* MC_MSG_DK_DIR */
    "Horizontal", /* MC_MSG_DK_HORIZ */
    "Vertical", /* MC_MSG_DK_VERT */
    "Dock settings:", /* MC_MSG_LBL_PREFS_DOCK */
    "Main", /* MC_MSG_DK_MAIN */
    "Custom", /* MC_MSG_PRESET_OWN */
    "Preset name:", /* MC_MSG_PRESET_NAME */
    "Preset \"%s\" already exists. Replace it?", /* MC_MSG_PRESET_ASK */
    "Replace|Cancel", /* MC_MSG_PRESET_ASK_GADS */
    "Cannot save a preset with this name.", /* MC_MSG_PRESET_FAIL */
    "Extras", /* MC_MSG_TAB_MARKS */
    "Icons & size", /* MC_MSG_GRP_ICONS */
    "Top bar", /* MC_MSG_GRP_BAR */
    "Labels", /* MC_MSG_GRP_LABELS_SHORT */
    "Icon spacing (px):", /* MC_MSG_LBL_SPACING */
    "Collapse arrow at end:", /* MC_MSG_LBL_FOLD */
    "Restore removed Dock", /* MC_MSG_PM_RESTORE_DOCK */
    "Launch clock:", /* MC_MSG_LBL_CLOCK */
    "Skin (shelf)", /* MC_MSG_BG_SKIN */
    "Icons above shelf (px):", /* MC_MSG_LBL_SKIN_LIFT */
    "Add plugin...", /* MC_MSG_PM_ADD_PLUGIN */
    "On click:", /* MC_MSG_IT_OPEN */
    "Add separator", /* MC_MSG_PM_SEP_ADD */
    "Add separator after icon", /* MC_MSG_PM_SEP_AFTER */
    "Move separator...", /* MC_MSG_PM_SEP_MOVE */
    "Remove separator", /* MC_MSG_PM_SEP_REMOVE */
    "Ops icon in Dock", /* MC_MSG_PM_OPS_ICON */
    "No room for everything: added %s of %s (limit: %s).", /* MC_MSG_DROP_FULL */
    "Added, but items that do not fit on the screen: %s.\nMake the icons smaller or remove some.", /* MC_MSG_DROP_HIDDEN */
    "_Test", /* MC_MSG_BTN_TEST */
    "Ops on bar:", /* MC_MSG_LBL_BAR_OPS */
    "Thumbnails on bar:", /* MC_MSG_LBL_BAR_THUMBS */
    "Map on bar:", /* MC_MSG_LBL_BAR_MAP */
    "Bar icons:", /* MC_MSG_LBL_BAR_LOOK */
    "Like system gadgets", /* MC_MSG_BAR_LOOK_SYSTEM */
    "Plain symbols", /* MC_MSG_BAR_LOOK_PLAIN */
    "Choose a picture for the bar", /* MC_MSG_REQ_BARIMG */
    "Your own picture: PNG with transparency, IFF or an icon.\nEmpty = drawn by the program.", /* MC_MSG_HELP_BARIMG */
    "Style", /* MC_MSG_SEC_STYLE */
    "Icons", /* MC_MSG_SEC_ICONS */
    "Windows", /* MC_MSG_SEC_WINDOWS */
    "Group settings...", /* MC_MSG_PM_GROUP_EDIT */
    "Remove from group", /* MC_MSG_PM_SUB_REMOVE */
    "Close", /* MC_MSG_PM_SUB_CLOSE */
    "Group settings", /* MC_MSG_DLG_GROUP_TITLE */
    "Group", /* MC_MSG_GRP_GROUP */
    "Contents", /* MC_MSG_GRP_CONTENTS */
    "Add...", /* MC_MSG_BTN_ADD */
    "Remove", /* MC_MSG_BTN_REMOVE */
    "Up", /* MC_MSG_BTN_UP */
    "Down", /* MC_MSG_BTN_DOWN */
    "Close the Preferences window first.", /* MC_MSG_CLOSE_PREFS */
    "Background", /* MC_MSG_GRP_GROUP_BG */
    "Fast drawing:", /* MC_MSG_LBL_FAST */
    "About Amigravity...", /* MC_MSG_ABOUT */
    "Dock and window overview for AmigaOS 3.x", /* MC_MSG_ABOUT_WHAT */
    "Author:", /* MC_MSG_ABOUT_AUTHOR */
    "Licence:", /* MC_MSG_ABOUT_LICENCE */
    "Page:", /* MC_MSG_ABOUT_PAGE */
    "System", /* MC_MSG_SEC_SYSTEM */
    "Copy", /* MC_MSG_SYS_COPY */
    "Useful when you report a problem.", /* MC_MSG_SYS_HINT */
    "Copied to the clipboard.", /* MC_MSG_SYS_COPIED */
    "The clipboard could not be used.", /* MC_MSG_SYS_NOCOPY */
    "Check for a new version...", /* MC_MSG_UPD_CHECK */
    "Check for a new version at start", /* MC_MSG_UPD_AUTO */
    "Amigravity update", /* MC_MSG_UPD_TITLE */
    "Checking for a new version...", /* MC_MSG_UPD_CHECKING */
    "You have the newest version.", /* MC_MSG_UPD_LATEST */
    "There is a new version:", /* MC_MSG_UPD_NEW */
    "Your version:", /* MC_MSG_UPD_YOURS */
    "There is no connection to the server.", /* MC_MSG_UPD_NONET */
    "The server gave an unexpected answer.", /* MC_MSG_UPD_ANSWER */
    "Update", /* MC_MSG_UPD_INSTALL */
    "Later", /* MC_MSG_UPD_LATER */
    "Downloading the new version...", /* MC_MSG_UPD_LOADING */
    "Checking the signature...", /* MC_MSG_UPD_VERIFYING */
    "Installing...", /* MC_MSG_UPD_UNPACKING */
    "The file is damaged or not genuine.\nNothing was changed.", /* MC_MSG_UPD_BADSIG */
    "The file could not be unpacked, C:lha is needed.\nYou will find it here:", /* MC_MSG_UPD_NOLHA */
    "The files could not be written.\nNothing was changed.", /* MC_MSG_UPD_NOWRITE */
    "The new version is installed.\nThe previous program stays as Amigravity.old.", /* MC_MSG_UPD_DONE */
    "Restart Amigravity", /* MC_MSG_UPD_RESTART */
    "Check now", /* MC_MSG_UPD_NOW */
    "Grip of dots", /* MC_MSG_SEP_GRIP */
    "Faint line", /* MC_MSG_SEP_FAINT */
    "Grip, then faint lines", /* MC_MSG_SEP_GRIPLINE */
    "Plugins", /* MC_MSG_SEC_PLUGINS */
    "Ticked plugins are in the Dock. Each has its own settings\nin the menu under the right mouse button on its icon.", /* MC_MSG_PLUG_HINT */
    "Clock", /* MC_MSG_PLUG_CLOCK */
    "Digital clock", /* MC_MSG_PLUG_DIGITAL */
    "Calendar", /* MC_MSG_PLUG_CALENDAR */
    "Loupe", /* MC_MSG_PLUG_LOUPE */
    "Reboot", /* MC_MSG_PLUG_REBOOT */
    "CPU and memory", /* MC_MSG_PLUG_MONITOR */
    "Disk space", /* MC_MSG_PLUG_DISKS */
    "Timer", /* MC_MSG_PLUG_TIMER */
    "Trashcan", /* MC_MSG_PLUG_TRASH */
    "Screenshot", /* MC_MSG_PLUG_SHOT */
    "Clipboard", /* MC_MSG_PLUG_CLIP */
    "Note", /* MC_MSG_PLUG_NOTE */
    "Name under icon:", /* MC_MSG_IT_CAPTION */
    "As in the settings", /* MC_MSG_CAP_COMMON */
    "Always shown", /* MC_MSG_CAP_SHOW */
    "Hidden", /* MC_MSG_CAP_HIDE */
    "The name under the icon.\nEmpty = the usual name.", /* MC_MSG_HELP_IT_LABEL */
    "Whether this icon has its name under it,\nwhatever the settings of the Dock say.", /* MC_MSG_HELP_IT_CAPTION */
    "What a click with the left button opens.", /* MC_MSG_HELP_IT_PROGRAM */
    "A picture instead of the usual one: an icon (.info)\nor an image, e.g. PNG. Empty = the usual icon.", /* MC_MSG_HELP_IT_ICON */
    "What the middle mouse button starts:\na program, a drawer or a Shell command.\nEmpty = nothing.", /* MC_MSG_HELP_IT_MIDDLE */
    "The name of an extra entry in this icon's menu\n(right mouse button), for example: Show startup", /* MC_MSG_HELP_IT_MENU_NAME */
    "What that entry starts: a program, a drawer\nor a Shell command, for example:\nSYS:Utilities/MultiView S:User-Startup\nEmpty = no entry.\nA plain click on the icon does not start it.", /* MC_MSG_HELP_IT_MENU_CMD */
    "What happens to a file dropped on this icon.", /* MC_MSG_HELP_IT_DROP */
    "For: Run command.\n{} stands for the dropped files, for example:\nC:LhA x {} RAM:", /* MC_MSG_HELP_IT_DROP_CMD */
    "The program a click on this plugin opens.", /* MC_MSG_HELP_IT_OPEN */
    "Screens:", /* MC_MSG_LBL_SCREENS */
    "Workbench and its clones", /* MC_MSG_SCREENS_WB */
    "All screens", /* MC_MSG_SCREENS_ALL */
    "Own picture:", /* MC_MSG_LBL_OWN_IMAGE */
    "Check a box to show the button on the bar. A picture of your own is optional:\nleave the field empty and the program draws its symbol.", /* MC_MSG_BAR_HINT */
    "active:", /* MC_MSG_DOT_ACTIVE */
    "running:", /* MC_MSG_DOT_RUNNING */
    "Colors:", /* MC_MSG_LBL_COLORS */
    "background:", /* MC_MSG_COL_BG */
    "text:", /* MC_MSG_COL_TEXT */
    "selected:", /* MC_MSG_COL_SEL */
    "Hide when overlapping a window:", /* MC_MSG_LBL_HIDE_LABELS_OVERLAP */
};

/* Small transcode pool if Polish AmigaPL locale is detected with ISO-8859-2 catalog */
#define MC_APL_POOL_SZ 8192
static char g_apl_pool[MC_APL_POOL_SZ];
static const char *g_apl_ptrs[MC_MSG_COUNT];
static BOOL g_apl_ready = FALSE;

static UBYTE iso2_to_amigapl_byte(UBYTE c) {
    switch (c) {
        case 0xb1: return 0xe2; /* a */
        case 0xe6: return 0xea; /* c */
        case 0xea: return 0xeb; /* e */
        case 0xb3: return 0xee; /* l */
        case 0xf1: return 0xef; /* n */
        case 0xf3: return 0xf3; /* o */
        case 0xb6: return 0xf4; /* s */
        case 0xbc: return 0xfa; /* z' */
        case 0xbf: return 0xfb; /* z. */
        case 0xa1: return 0xc2; /* A */
        case 0xc6: return 0xca; /* C */
        case 0xca: return 0xcb; /* E */
        case 0xa3: return 0xce; /* L */
        case 0xd1: return 0xcf; /* N */
        case 0xd3: return 0xd3; /* O */
        case 0xa6: return 0xd4; /* S */
        case 0xac: return 0xda; /* Z' */
        case 0xaf: return 0xdb; /* Z. */
        default:   return c;
    }
}

static BOOL is_polish_locale(struct Locale *loc) {
    const char *name;
    if (!loc || !loc->loc_LocaleName) return FALSE;
    name = (const char *)loc->loc_LocaleName;
    return (name[0] == 'p' && name[1] == 'o' && name[2] == 'l' &&
            name[3] == 's' && name[4] == 'k' && name[5] == 'i');
}

static BOOL detect_amigapl_locale(struct Locale *loc) {
    STRPTR fri;
    const UBYTE *p;
    if (!LocaleBase || !loc) return FALSE;
    fri = GetLocaleStr(loc, DAY_6);
    if (!fri) return FALSE;
    p = (const UBYTE *)fri;
    while (*p) {
        if (*p == 0xe2) return TRUE;
        if (*p == 0xb1) return FALSE;
        p++;
    }
    return FALSE;
}

static void build_amigapl_catalog_cache(void) {
    ULONG off = 0;
    int i;
    for (i = 0; i < MC_MSG_COUNT; i++) {
        const char *src = (const char *)GetCatalogStr(g_catalog, (LONG)i, (CONST_STRPTR)g_en_strings[i]);
        ULONG len = rt_strlen(src);
        if (off + len + 1 <= MC_APL_POOL_SZ) {
            ULONG k;
            char *dst = &g_apl_pool[off];
            for (k = 0; k < len; k++) {
                dst[k] = (char)iso2_to_amigapl_byte((UBYTE)src[k]);
            }
            dst[len] = '\0';
            g_apl_ptrs[i] = dst;
            off += len + 1;
        } else {
            g_apl_ptrs[i] = src;
        }
    }
    g_apl_ready = TRUE;
}

void mc_locale_init(void) {
    if (!LocaleBase) {
        LocaleBase = (struct LocaleBase *)OpenLibrary((CONST_STRPTR)"locale.library", 38);
    }
    if (LocaleBase) {
        struct TagItem ctags[3];
        g_locale = OpenLocale(NULL);

        ctags[0].ti_Tag = OC_BuiltInLanguage; ctags[0].ti_Data = (ULONG)"english";
        ctags[1].ti_Tag = OC_Version;         ctags[1].ti_Data = 1;
        ctags[2].ti_Tag = TAG_DONE;           ctags[2].ti_Data = 0;
        g_catalog = OpenCatalogA(g_locale, (CONST_STRPTR)"Amigravity.catalog", ctags);

        if (g_catalog && is_polish_locale(g_locale) && detect_amigapl_locale(g_locale)) {
            g_is_amigapl = TRUE;
            build_amigapl_catalog_cache();
        }
    }
}

void mc_locale_shutdown(void) {
    if (LocaleBase) {
        if (g_catalog) {
            CloseCatalog(g_catalog);
            g_catalog = NULL;
        }
        if (g_locale) {
            CloseLocale(g_locale);
            g_locale = NULL;
        }
        CloseLibrary((struct Library *)LocaleBase);
        LocaleBase = NULL;
    }
}

const char *mc_str(McStrId id) {
    if (id < 0 || id >= MC_MSG_COUNT) return "";
    if (g_is_amigapl && g_apl_ready) {
        return g_apl_ptrs[id];
    }
    if (LocaleBase && g_catalog) {
        return (const char *)GetCatalogStr(g_catalog, (LONG)id, (CONST_STRPTR)g_en_strings[id]);
    }
    return g_en_strings[id];
}
