#ifndef MP64_RESOURCE_H
#define MP64_RESOURCE_H

#define IDI_MP64 101

// Custom application messages
#define WM_M64_AUTOSTART     (WM_APP + 1)
#define WM_M64_CIA_LOG       (WM_APP + 2)
#define WM_M64_THEME_CHANGED (WM_APP + 3)

// Timers
#define IDT_SCREEN_TIMER    1
#define IDT_MAIN_IRQ_TIMER  2
#define IDT_JOY_CAPTURE     3

// Main debug window menu commands
#define IDM_FILE_SAVE_STATE     1001
#define IDM_FILE_LOAD_STATE     1002
#define IDM_FILE_EXIT           1003
#define IDM_FILE_QUICK_SAVE     1004
#define IDM_FILE_QUICK_LOAD     1005

#define IDM_EMU_EMULATE         1101
#define IDM_EMU_STOP            1102
#define IDM_EMU_STEP            1103
#define IDM_EMU_RESUME          1104
#define IDM_EMU_COLD_RESET      1105
#define IDM_EMU_WARM_RESET      1106
#define IDM_EMU_VIDEO_PAL       1107
#define IDM_EMU_VIDEO_NTSC      1108
#define IDM_EMU_SID_6581        1109
#define IDM_EMU_SID_8580        1110
#define IDM_EMU_MUTE_SID        1111

#define IDM_DRIVE_ATTACH_1541   1201
#define IDM_DRIVE_ATTACH_DISC   1202
#define IDM_DRIVE_EJECT_DISC    1203
#define IDM_DRIVE_LOAD_PRG      1204
#define IDM_DRIVE_ATTACH_CART   1205
#define IDM_DRIVE_DETACH_CART   1206
#define IDM_DRIVE_ATTACH_TAP    1207
#define IDM_DRIVE_TAPE_PLAY     1208
#define IDM_DRIVE_DETACH_TAP    1209

#define IDM_ROMS_LOAD           1301
#define IDM_CTRL_SETUP          1401
#define IDM_WIN_CIA_DEBUG       1501
#define IDM_WIN_DISASM          1502
#define IDM_WIN_FULLSCREEN      1503
#define IDM_WIN_THEME_AUTO      1504
#define IDM_WIN_THEME_LIGHT     1505
#define IDM_WIN_THEME_DARK      1506
#define IDM_HELP_ABOUT          1601

// Screen context menu commands
#define IDM_PM_ATTACH_DISK      2001
#define IDM_PM_EJECT_DISK       2002
#define IDM_PM_LOAD_PRG         2003
#define IDM_PM_ATTACH_CART      2004
#define IDM_PM_DETACH_CART      2005
#define IDM_PM_ATTACH_TAP       2006
#define IDM_PM_TAPE_PLAY        2007
#define IDM_PM_DETACH_TAP       2008
#define IDM_PM_CONTROLLERS      2009
#define IDM_PM_VIDEO_PAL        2010
#define IDM_PM_VIDEO_NTSC       2011
#define IDM_PM_SID_6581         2012
#define IDM_PM_SID_8580         2013
#define IDM_PM_MUTE_SID         2014
#define IDM_PM_WARM_RESET       2015
#define IDM_PM_COLD_RESET       2016
#define IDM_PM_RUN_STOP         2017
#define IDM_PM_DEBUG_WINDOW     2018
#define IDM_PM_EXIT             2019
#define IDM_PM_SAVE_STATE       2020
#define IDM_PM_LOAD_STATE       2021
#define IDM_PM_QUICK_SAVE       2022
#define IDM_PM_QUICK_LOAD       2023
#define IDM_PM_FULLSCREEN       2024
#define IDM_PM_ABOUT            2025
#define IDM_PM_THEME_AUTO       2026
#define IDM_PM_THEME_LIGHT      2027
#define IDM_PM_THEME_DARK       2028

// Main debug window control IDs
#define IDC_MAIN_EMULATE        3001
#define IDC_MAIN_COLD_RESET     3002
#define IDC_MAIN_WARM_RESET     3003
#define IDC_MAIN_DISASSEMBLE    3004
#define IDC_MAIN_EDT_ADDRESS    3005
#define IDC_MAIN_CLEAR_MEMO     3006
#define IDC_MAIN_CLEAR_REGS     3007
#define IDC_MAIN_IRQ            3008
#define IDC_MAIN_UPDATE_SCREEN  3009
#define IDC_MAIN_LOAD_TESTS     3010
#define IDC_MAIN_CHK_BREAK_IRQ  3011
#define IDC_MAIN_EDT_RUN_FROM   3012
#define IDC_MAIN_EDT_BREAK      3013
#define IDC_MAIN_LBL_REP        3014
#define IDC_MAIN_EDT_DEBUG      3015
#define IDC_MAIN_EDT_STATUS     3016
#define IDC_MAIN_EDT_STATUSFLAG 3017
#define IDC_MAIN_DUMP_STACK     3018
#define IDC_MAIN_DUMP_MEMORY    3019
#define IDC_MAIN_EDT_DUMPMEM    3020
#define IDC_MAIN_POKE           3021
#define IDC_MAIN_EDT_POKEADDR   3022
#define IDC_MAIN_EDT_POKEVAL    3023
#define IDC_MAIN_LBL_TEST       3024
#define IDC_MAIN_EDT_NOTE       3025

// Output / Disassemble / CIA Debug toolbar IDs
#define IDC_OUT_EDIT            3101
#define IDC_OUT_CLEAR           3102
#define IDC_OUT_SAVE            3103

// Disk Drive 1541 dialog control IDs
#define IDC_D1541_FOLDER_BTN    3201
#define IDC_D1541_FOLDER_EDIT   3202
#define IDC_D1541_LIST          3203
#define IDC_D1541_ATTACH        3204
#define IDC_D1541_CANCEL        3205
#define IDC_D1541_UP_BTN        3206
#define IDC_D1541_GO_BTN        3207
#define IDC_D1541_SHOW_ALL      3208
#define IDC_D1541_STATUS        3209

// Controller mapping window control IDs
#define IDC_JOY_PORT_LIST       3301
#define IDC_JOY_MODE_LIST       3302
#define IDC_JOY_DEVICE_LIST     3303
#define IDC_JOY_ED_TOP          3304
#define IDC_JOY_ED_BOTTOM       3305
#define IDC_JOY_ED_LEFT         3306
#define IDC_JOY_ED_RIGHT        3307
#define IDC_JOY_ED_FIRE1        3308
#define IDC_JOY_ED_FIRE2        3309
#define IDC_JOY_ED_FIRE3        3310
#define IDC_JOY_OK              3311
#define IDC_JOY_CANCEL          3312

#endif // MP64_RESOURCE_H
