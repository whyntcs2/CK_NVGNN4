#ifndef CTRL_INTERNAL_H
#define CTRL_INTERNAL_H

#include "task_control.h"
#include "task.h"
#include "task_as608.h"
#include "task_keypad.h"
#include "task_servo.h"
#include "task_buzzer.h"
#include "task_oled.h"
#include "flash_store.h"
#include "task_comm.h"
#include "comm_config.h"
#ifdef COMM_BENCH
#include "comm_bench.h"
#endif
#include "comm_key.h"

#define CTRL_TASK_STACK         256
#define CTRL_OLED_WAIT_MS       100U
#define CTRL_CMD_WAIT_MS        500U
#define CTRL_WDT_WAKE_MS        1000U
#define CTRL_MSG_MS             3000U

#define CTRL_MAX_FINGER_FAIL    3U
#define CTRL_MAX_PIN_FAIL       3U
#define CTRL_PIN_LEN            FLASH_STORE_PIN_LEN
#define CTRL_PIN_IDLE_MS        30000U
#define CTRL_RESUME_MS          30000U

#define CTRL_KEY_CLEAR          'C'
#define CTRL_KEY_PIN            '*'

#define CTRL_LOCK_MS            300000UL
#define CTRL_MAX_ADMIN_FAIL     3U

#define CTRL_MENU_IDLE_MS       30000U
#define CTRL_LIST_ROWS          3U
#define CTRL_KEY_OK             '#'
#define CTRL_KEY_BACK           'B'
#define CTRL_KEY_UP             'A'
#define CTRL_KEY_DOWN           'B'

#define CTRL_REMOTE_MS          5000UL

#define LOG_M_FINGER            1U
#define LOG_M_PIN               2U
#define LOG_M_SYSTEM            3U
#define LOG_RES_FAIL            0U
#define LOG_RES_OK              1U
#define LOG_RES_WARN            2U
#define LOG_DOOR_CLOSED         0U
#define LOG_DOOR_OPEN           1U
#define LOG_USER_NONE           0xFFFFU

#define LOG_R_OPEN              0U
#define LOG_R_FINGER_FAIL       1U
#define LOG_R_PIN_FAIL          2U
#define LOG_R_TO_PIN            3U
#define LOG_R_LOCK              4U
#define LOG_R_LOCK_RESTART      5U
#define LOG_R_LOCK_BOOT         6U
#define LOG_R_ADMIN_UNLOCK      7U
#define LOG_R_LOCK_TIMEOUT      8U
#define LOG_R_ADMIN_FAIL        9U
#define LOG_R_ADD               10U
#define LOG_R_DELETE            11U
#define LOG_R_REENROLL          12U
#define LOG_R_CHANGE_PIN        13U
#define LOG_R_BOOT              14U
#define LOG_R_REMOTE_OPEN       15U
#define LOG_R_REMOTE_DELETE     16U
#define LOG_R_REMOTE_FINGER     17U

typedef enum {
    CTRL_STATE_SCAN = 0,
    CTRL_STATE_PIN,
    CTRL_STATE_WAIT_RESUME,
    CTRL_STATE_LOCKED,
    CTRL_STATE_OTA,
    CTRL_STATE_MENU_AUTH,
    CTRL_STATE_MENU_MAIN,
    CTRL_STATE_MENU_LIST,
    CTRL_STATE_MENU_CONFIRM,
    CTRL_STATE_MENU_PIN,
    CTRL_STATE_MENU_BUSY
} Ctrl_State;

typedef enum {
    CTRL_ITEM_NONE = 0,
    CTRL_ITEM_ADD,
    CTRL_ITEM_DELETE,
    CTRL_ITEM_REENROLL,
    CTRL_ITEM_LOOKUP,
    CTRL_ITEM_CHANGE_PIN,
    CTRL_ITEM_UNDO_ADD
} Ctrl_MenuItem;

typedef struct {
    Ctrl_State    eState;
    uint8_t       ucFingerFail;
    uint8_t       ucPinFail;
    char          cPinBuf[CTRL_PIN_LEN + 1];
    uint8_t       ucPinLen;
    TickType_t    xStateSince;
    BaseType_t    xRedrawPending;
    TickType_t    xRedrawSince;
    uint8_t       ucAdminFail;
    TickType_t    xLockSince;
    uint16_t      usLockShownSec;
    char          cPins[FLASH_STORE_MAX_PIN][FLASH_STORE_PIN_LEN];
    uint8_t       ucSensorOk;
    uint16_t      usSensorCount;
    uint8_t       ucLink;
    uint8_t       ucWifi;
    Ctrl_MenuItem eMenuItem;
    uint16_t      usMenuId;
    BaseType_t    xWaitIndex;
    uint16_t      usListCount;
    uint16_t      usListPos;
    uint16_t      usListTop;
    TickType_t    xDoorUntil;
    uint8_t       ucDoorOpen;
    uint8_t       ucRemoteCmd;
    uint16_t      usRemoteId;
    uint32_t      ulRemoteCounter;
    TickType_t    xRemoteSince;
    uint8_t       ucRemoteLate;
} Ctrl_Context;

extern Ctrl_Context xCtrl;

void       vCtrlLog(uint16_t usUser, uint8_t ucMethod, uint8_t ucResult, uint8_t ucDoor, uint8_t ucReason);
void       vCtrlBackToScan(void);
void       vCtrlEnterLock(uint8_t ucReason);
BaseType_t xCtrlFindPin(const char *pcPin, uint16_t *pusId);
BaseType_t xCtrlClearPin(uint16_t usId);
TickType_t xCtrlTicksLeft(TickType_t xSince, uint32_t ulMs, TickType_t xNow);
uint16_t   usCtrlLockSecondsLeft(void);

BaseType_t xCtrlIsMenuState(void);
void       vCtrlEnterMenu(void);
void       vCtrlExitMenu(void);
void       vCtrlMenuMain(void);
void       vCtrlHandleMenuKey(char cKey);
void       vCtrlHandleMenuEvent(const AS608_Event *pxEvent);
void       vCtrlMenuDone(void);
BaseType_t xCtrlListIdAt(uint16_t usOrder, uint16_t *pusId);

void       vCtrlLine(uint8_t ucLine, const char *pcText);
void       vCtrlLineNumber(uint8_t ucLine, const char *pcPrefix, uint16_t usNumber, const char *pcSuffix);
void       vCtrlShowMask(uint8_t ucLine, const char *pcPrefix, uint8_t ucLen);
uint8_t    ucCtrlAppendText(char *pcBuf, uint8_t ucLen, const char *pcText);
uint8_t    ucCtrlAppendNumber(char *pcBuf, uint8_t ucLen, uint16_t usNumber);
void       vCtrlShowStatus(void);
void       vCtrlShowWho(uint8_t ucLine, uint16_t usId);
void       vCtrlShowState(void);
void       vCtrlShowTemp(void);
void       vCtrlShowLock(void);
void       vCtrlShowCountdown(uint16_t usSeconds);
void       vCtrlShowResumeLeft(void);
void       vCtrlShowPinEntry(void);
void       vCtrlShowMenu(void);
void       vCtrlShowList(void);
void       vCtrlShowDiag(void);
#ifdef COMM_BENCH
void       vCtrlShowBench(void);
#endif

#endif
