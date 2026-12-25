// Resource, command and control ids. The end-to-end test uses them to press the real buttons.
#pragma once

#define IDI_DESKCAM 1
#define IDI_SENDING 2 // The same with an arrow, while DeskCam sends.

#define IDM_CHOOSE 101
#define IDM_TOGGLE 102
#define IDM_720P   103
#define IDM_1080P  104
#define IDM_QUIT   105
#define IDM_HIDE_TITLE_BAR 106
#define IDM_RECEIVE 107
#define IDM_STOP_SENDING 108
#define IDM_ABOUT 109

// The question whether another machine may send its picture.
#define IDC_ALLOW   301
#define IDC_REFUSE  302

#define IDM_FORGET_FIRST 1000 // One for each approved machine, in the order of the menu.
#define IDM_FORGET_LAST  1999
#define IDM_SEND_FIRST   2000 // One for each machine under "Send to", in the order of the menu.
#define IDM_SEND_LAST    2999

// A property of the tray window: how many notifications Windows has shown. Only the end-to-end test reads it.
#define kNotificationsShown L"DeskCamNotificationsShown"

#define IDC_LIST    201
#define IDC_USE     202
#define IDC_PREVIEW 203

#define IDD_ABOUT 400
#define IDC_ABOUT_NAME    401
#define IDC_ABOUT_VERSION 402
#define IDC_ABOUT_TEXT    403
#define IDC_ABOUT_LINK    404
