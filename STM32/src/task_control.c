#include "ctrl_internal.h"
#include "task_led.h"

_Static_assert(sizeof(CTRL_ADMIN_PIN) == CTRL_PIN_LEN + 1, "CTRL_ADMIN_PIN phai dung 4 phim");

Ctrl_Context xCtrl = {
    .usLockShownSec = 0xFFFFU,
    .ucSensorOk     = 2U
};

static QueueSetHandle_t xEventSet   = NULL;
static QueueHandle_t    xKeyQueue   = NULL;
static QueueHandle_t    xAs608Queue = NULL;
static QueueHandle_t    xCommQueue  = NULL;

static void       vTaskControl(void *pvParameters);
static void       prvHandleKey(char cKey);
static void       prvHandleEvent(const AS608_Event *pxEvent);
static void       prvCheckTimers(void);
static TickType_t prvTicksToNextTimer(void);
static void       prvEnterPin(void);
static void       prvCheckPin(void);
static void       prvHandleLockKey(char cKey);
static void       prvUnlock(uint8_t ucReason);
static void       prvLoadPins(void);
static void       prvHandleComm(const Comm_Event *pxComm);
static void       prvOpenDoor(void);
static void       prvCloseDoor(void);
static void       prvRemote(const Comm_Event *pxCmd);
static void       prvRemoteEnd(uint8_t ucStatus);
static void       prvRemoteGiveUp(void);
static BaseType_t prvRemoteLate(const AS608_Event *pxEvent);
static void       prvReportStatus(void);

BaseType_t xTaskControlCreate(UBaseType_t uxPriority)
{
    UBaseType_t uxLen;

    xKeyQueue   = xTaskKeypadQueue();
    xAs608Queue = xTaskAS608EventQueue();
    xCommQueue  = xTaskCommEventQueue();
    if (xKeyQueue == NULL || xAs608Queue == NULL) {
        return pdFAIL;
    }
    uxLen = uxQueueSpacesAvailable(xKeyQueue) + uxQueueSpacesAvailable(xAs608Queue) +
            ((xCommQueue != NULL) ? uxQueueSpacesAvailable(xCommQueue) : 0U);
    xEventSet = xQueueCreateSet(uxLen);
    if (xEventSet == NULL ||
        xQueueAddToSet(xKeyQueue, xEventSet) != pdPASS ||
        xQueueAddToSet(xAs608Queue, xEventSet) != pdPASS ||
        (xCommQueue != NULL && xQueueAddToSet(xCommQueue, xEventSet) != pdPASS)) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskControl, "CTRL", CTRL_TASK_STACK, NULL, uxPriority, NULL);
}

static void vTaskControl(void *pvParameters)
{
    AS608_Event            xEvent;
    Comm_Event             xComm;
    char                   cKey;
    QueueSetMemberHandle_t xMember;

    (void)pvParameters;

    xTaskOledPrint(0, 1, "KHOA CUA VAN TAY", CTRL_OLED_WAIT_MS / portTICK_RATE_MS);
    vCtrlLine(1, "---------------------");

    prvLoadPins();
    vCtrlShowStatus();
    vCtrlLog(LOG_USER_NONE, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_CLOSED, LOG_R_BOOT);

    xCtrl.ucPinFail = ucFlashStoreGetPinFails();
    if (xFlashStoreIsLocked() == pdTRUE || xCtrl.ucPinFail >= CTRL_MAX_PIN_FAIL) {
        xCtrl.ucAdminFail = CTRL_MAX_ADMIN_FAIL;
        vCtrlEnterLock(LOG_R_LOCK_BOOT);
    } else {
        vCtrlShowState();
    }

    vTaskLedWatch(LED_WDT_CTRL);

    for (;;)
    {
        vTaskLedHeartbeat(LED_WDT_CTRL);
        xMember = xQueueSelectFromSet(xEventSet, prvTicksToNextTimer());

        if (xMember == xKeyQueue) {
            if (xTaskKeypadGetKey(&cKey, 0) == pdPASS) {
                prvHandleKey(cKey);
            }
        } else if (xMember == xAs608Queue) {
            if (xTaskAS608GetEvent(&xEvent, 0) == pdPASS) {
                prvHandleEvent(&xEvent);
            }
        } else if (xMember != NULL && xMember == xCommQueue) {
            if (xTaskCommGetEvent(&xComm, 0) == pdPASS) {
                prvHandleComm(&xComm);
            }
        }

        prvCheckTimers();
        prvReportStatus();
    }
}

static void prvHandleKey(char cKey)
{
    if (xCtrl.eState == CTRL_STATE_OTA || xCtrl.ucRemoteCmd != 0U) {
        return;
    }
    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        prvHandleLockKey(cKey);
        return;
    }
    if (xCtrlIsMenuState() == pdTRUE) {
        vCtrlHandleMenuKey(cKey);
        return;
    }
    if (cKey == KEYPAD_KEY_MENU) {
        vCtrlEnterMenu();
        return;
    }
    if (xCtrl.eState == CTRL_STATE_SCAN && cKey == CTRL_KEY_PIN) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        prvEnterPin();
        return;
    }
    if (xCtrl.eState != CTRL_STATE_PIN) {
        return;
    }
    if (cKey == CTRL_KEY_BACK) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlBackToScan();
        return;
    }

    xCtrl.xStateSince = xTaskGetTickCount();

    if (cKey == CTRL_KEY_CLEAR) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        xCtrl.ucPinLen = 0U;
        vCtrlShowPinEntry();
    } else if (cKey >= '0' && cKey <= '9') {
        xCtrl.cPinBuf[xCtrl.ucPinLen++] = cKey;
        if (xCtrl.ucPinLen >= CTRL_PIN_LEN) {
            xCtrl.cPinBuf[CTRL_PIN_LEN] = '\0';
            prvCheckPin();
        } else {
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            vCtrlShowPinEntry();
        }
    }
}

static void prvCheckPin(void)
{
    uint16_t usId;

    xCtrl.ucPinLen = 0U;

    if (xCtrlFindPin(xCtrl.cPinBuf, &usId) == pdTRUE) {
        xCtrl.ucPinFail    = 0U;
        xFlashStoreSetPinFails(0);
        xCtrl.ucFingerFail = 0U;
        prvOpenDoor();
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        xCtrl.eState      = CTRL_STATE_WAIT_RESUME;
        xCtrl.xStateSince = xTaskGetTickCount();
        vCtrlLog(usId, LOG_M_PIN, LOG_RES_OK, LOG_DOOR_OPEN, LOG_R_OPEN);
        vCtrlLine(2, "MO CUA BANG PIN");
        vCtrlShowWho(3, usId);
        vCtrlLine(4, "");
        vCtrlLine(6, "");
        vCtrlShowTemp();
        return;
    }

    xCtrl.ucPinFail++;
    xFlashStoreSetPinFails(xCtrl.ucPinFail);
    vCtrlLog(LOG_USER_NONE, LOG_M_PIN, LOG_RES_FAIL, LOG_DOOR_CLOSED, LOG_R_PIN_FAIL);

    if (xCtrl.ucPinFail >= CTRL_MAX_PIN_FAIL) {
        vCtrlEnterLock(LOG_R_LOCK);
        return;
    }

    xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
    vCtrlShowPinEntry();
}

static void prvHandleLockKey(char cKey)
{
    uint8_t i;
    uint8_t ucDiff = 0U;

    if (xCtrl.ucAdminFail >= CTRL_MAX_ADMIN_FAIL) {
        return;
    }
    if (cKey == KEYPAD_KEY_MENU) {
        return;
    }
    if (cKey == CTRL_KEY_CLEAR) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        xCtrl.ucPinLen = 0U;
        vCtrlShowLock();
        return;
    }

    xCtrl.cPinBuf[xCtrl.ucPinLen++] = cKey;
    if (xCtrl.ucPinLen < CTRL_PIN_LEN) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlShowLock();
        return;
    }

    xCtrl.cPinBuf[CTRL_PIN_LEN] = '\0';
    xCtrl.ucPinLen = 0U;
    for (i = 0U; i < CTRL_PIN_LEN; i++) {
        ucDiff |= (uint8_t)(xCtrl.cPinBuf[i] ^ CTRL_ADMIN_PIN[i]);
    }
    if (ucDiff == 0U) {
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        prvUnlock(LOG_R_ADMIN_UNLOCK);
        vCtrlLine(2, "ADMIN DA MO KHOA");
        vCtrlShowTemp();
        return;
    }

    xCtrl.ucAdminFail++;
    vCtrlLog(LOG_USER_NONE, LOG_M_PIN, LOG_RES_FAIL, LOG_DOOR_CLOSED, LOG_R_ADMIN_FAIL);
    if (xCtrl.ucAdminFail >= CTRL_MAX_ADMIN_FAIL) {
        vCtrlEnterLock(LOG_R_LOCK_RESTART);
        return;
    }
    xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
    vCtrlShowLock();
}

void vCtrlEnterLock(uint8_t ucReason)
{
    xTaskAS608SendCommand(AS608_CMD_PAUSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    prvCloseDoor();
    xFlashStoreSetLocked(pdTRUE);
    xTaskBuzzerPlay(BUZZER_SOUND_WARNING, 0);
    vCtrlLog(LOG_USER_NONE, LOG_M_SYSTEM, LOG_RES_WARN, LOG_DOOR_CLOSED, ucReason);

    xCtrl.eState         = CTRL_STATE_LOCKED;
    xCtrl.xLockSince     = xTaskGetTickCount();
    xCtrl.ucPinLen       = 0U;
    xCtrl.xRedrawPending = pdFALSE;
    xCtrl.usLockShownSec = 0xFFFFU;
    vCtrlShowLock();
}

static void prvUnlock(uint8_t ucReason)
{
    vCtrlLog(LOG_USER_NONE, (ucReason == LOG_R_ADMIN_UNLOCK) ? LOG_M_PIN : LOG_M_SYSTEM,
             LOG_RES_OK, LOG_DOOR_CLOSED, ucReason);
    xFlashStoreSetLocked(pdFALSE);
    xCtrl.ucPinFail   = 0U;
    xCtrl.ucAdminFail = 0U;
    vCtrlBackToScan();
}

void vCtrlLog(uint16_t usUser, uint8_t ucMethod, uint8_t ucResult, uint8_t ucDoor, uint8_t ucReason)
{
    (void)xTaskCommLog(usUser, ucMethod, ucResult, ucDoor, ucReason);
}

uint16_t usCtrlLockSecondsLeft(void)
{
    TickType_t xElapsed = (TickType_t)(xTaskGetTickCount() - xCtrl.xLockSince);
    TickType_t xTotal   = (TickType_t)(CTRL_LOCK_MS / portTICK_RATE_MS);
    TickType_t xLeft;

    if (xElapsed >= xTotal) {
        return 0U;
    }
    xLeft = xTotal - xElapsed;
    return (uint16_t)((xLeft + (1000U / portTICK_RATE_MS) - 1U) / (1000U / portTICK_RATE_MS));
}

static void prvLoadPins(void)
{
    (void)xFlashStoreLoadPins(xCtrl.cPins);
}

BaseType_t xCtrlFindPin(const char *pcPin, uint16_t *pusId)
{
    uint16_t   i;
    uint8_t    j;
    BaseType_t xFound = pdFALSE;
    uint16_t   usMatch = 0U;

    for (i = 0U; i < FLASH_STORE_MAX_PIN; i++) {
        uint8_t ucDiff  = 0U;
        uint8_t ucEmpty = (xCtrl.cPins[i][0] == FLASH_STORE_PIN_EMPTY) ? 1U : 0U;

        for (j = 0U; j < CTRL_PIN_LEN; j++) {
            ucDiff |= (uint8_t)(xCtrl.cPins[i][j] ^ pcPin[j]);
        }
        if (ucEmpty == 0U && ucDiff == 0U && xFound == pdFALSE) {
            usMatch = i;
            xFound  = pdTRUE;
        }
    }
    if (xFound == pdTRUE) {
        *pusId = usMatch;
    }
    return xFound;
}

static void prvHandleEvent(const AS608_Event *pxEvent)
{
    if (xCtrl.eState == CTRL_STATE_OTA) {
        return;
    }
    if (xCtrl.ucRemoteLate != 0U && prvRemoteLate(pxEvent) == pdTRUE) {
        return;
    }
    if (xCtrlIsMenuState() == pdTRUE) {
        vCtrlHandleMenuEvent(pxEvent);
        return;
    }

    switch (pxEvent->eType) {
    case AS608_EVT_READY:
        xCtrl.ucSensorOk    = 1U;
        xCtrl.usSensorCount = pxEvent->usId;
        vCtrlShowStatus();
        break;

    case AS608_EVT_ERROR:
        xCtrl.ucSensorOk = 0U;
        vCtrlShowStatus();
        if (xCtrl.ucRemoteCmd != 0U) {
            if (pxEvent->usId == xCtrl.usRemoteId && pxEvent->usValue != 0xFFU) {
                prvRemoteEnd(COMM_CMD_FAILED);
            } else {
                prvRemoteGiveUp();
            }
        }
        break;

    case AS608_EVT_INDEX_READY:
        xCtrl.usSensorCount = pxEvent->usId;
        vCtrlShowStatus();
        break;

    case AS608_EVT_MATCH:
        if (xCtrl.eState != CTRL_STATE_SCAN) {
            break;
        }
        xCtrl.ucFingerFail = 0U;
        if (xCtrl.ucPinFail != 0U) {
            xCtrl.ucPinFail = 0U;
            xFlashStoreSetPinFails(0);
        }
        prvOpenDoor();
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        vCtrlLog(pxEvent->usId, LOG_M_FINGER, LOG_RES_OK, LOG_DOOR_OPEN, LOG_R_OPEN);
        vCtrlLine(2, "MO CUA");
        vCtrlShowWho(3, pxEvent->usId);
        vCtrlLine(4, "");
        vCtrlShowTemp();
        break;

    case AS608_EVT_NO_MATCH:
        if (xCtrl.eState != CTRL_STATE_SCAN) {
            break;
        }
        xCtrl.ucFingerFail++;
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlLog(LOG_USER_NONE, LOG_M_FINGER, LOG_RES_FAIL, LOG_DOOR_CLOSED, LOG_R_FINGER_FAIL);
        if (xCtrl.ucFingerFail >= CTRL_MAX_FINGER_FAIL) {
            vCtrlLog(LOG_USER_NONE, LOG_M_SYSTEM, LOG_RES_WARN, LOG_DOOR_CLOSED, LOG_R_TO_PIN);
            prvEnterPin();
        } else {
            vCtrlLine(2, "SAI VAN TAY");
            vCtrlLineNumber(3, "LAN ", xCtrl.ucFingerFail, "/3");
            vCtrlLine(4, "");
            vCtrlShowTemp();
        }
        break;

    case AS608_EVT_BAD_IMAGE:
        vCtrlLine(2, "ANH XAU");
        vCtrlLine(3, "DAT LAI NGON TAY");
        vCtrlLine(4, "");
        vCtrlShowTemp();
        break;

    case AS608_EVT_DELETED:
        if (xCtrl.ucRemoteCmd != 0U && pxEvent->usId == xCtrl.usRemoteId) {
            if (xCtrl.ucRemoteCmd == COMM_CMD_DELETE_USER && xCtrlClearPin(xCtrl.usRemoteId) != pdPASS) {
                xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
                vCtrlLine(2, "LOI GHI FLASH");
                vCtrlShowTemp();
                xTaskAS608SendCommand(AS608_CMD_READ_INDEX, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
                prvRemoteEnd(COMM_CMD_FAILED);
                break;
            }
            vCtrlLog(xCtrl.usRemoteId, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_CLOSED,
                     (xCtrl.ucRemoteCmd == COMM_CMD_DELETE_USER) ? LOG_R_REMOTE_DELETE : LOG_R_REMOTE_FINGER);
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            vCtrlLineNumber(2, "XOA TU XA ID ", xCtrl.usRemoteId, "");
            vCtrlLine(3, (xCtrl.ucRemoteCmd == COMM_CMD_DELETE_USER) ? "VAN TAY + PIN" : "CHI VAN TAY");
            vCtrlLine(4, "");
            vCtrlShowTemp();
            xTaskAS608SendCommand(AS608_CMD_READ_INDEX, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
            prvRemoteEnd(COMM_CMD_DONE);
            break;
        }
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        if (xCtrl.usSensorCount > 0U) {
            xCtrl.usSensorCount--;
        }
        vCtrlLineNumber(2, "DA XOA ID ", pxEvent->usId, "");
        vCtrlShowStatus();
        vCtrlLine(3, "");
        vCtrlShowTemp();
        break;

    default:
        break;
    }
}

static void prvEnterPin(void)
{
    xTaskAS608SendCommand(AS608_CMD_PAUSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.eState         = CTRL_STATE_PIN;
    xCtrl.ucFingerFail   = 0U;
    xCtrl.ucPinLen       = 0U;
    xCtrl.xStateSince    = xTaskGetTickCount();
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowPinEntry();
}

void vCtrlBackToScan(void)
{
    xTaskAS608SendCommand(AS608_CMD_RESUME, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.eState         = CTRL_STATE_SCAN;
    xCtrl.ucFingerFail   = 0U;
    xCtrl.ucPinLen       = 0U;
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowState();
}

static void prvCheckTimers(void)
{
    TickType_t xNow = xTaskGetTickCount();
    uint16_t   usLeft;

    if (xCtrl.ucDoorOpen != 0U && (int32_t)(xCtrl.xDoorUntil - xNow) <= 0) {
        xCtrl.ucDoorOpen = 0U;
    }

    if (xCtrl.ucRemoteCmd != 0U &&
        (TickType_t)(xNow - xCtrl.xRemoteSince) >= (CTRL_REMOTE_MS / portTICK_RATE_MS)) {
        prvRemoteGiveUp();
    }

    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        usLeft = usCtrlLockSecondsLeft();
        if (usLeft == 0U) {
            prvUnlock(LOG_R_LOCK_TIMEOUT);
        } else if (usLeft != xCtrl.usLockShownSec) {
            vCtrlShowCountdown(usLeft);
        }
        return;
    }

    if (xCtrl.eState == CTRL_STATE_PIN &&
        (TickType_t)(xNow - xCtrl.xStateSince) >= (CTRL_PIN_IDLE_MS / portTICK_RATE_MS)) {
        vCtrlBackToScan();
        return;
    }

    if (xCtrl.eState == CTRL_STATE_WAIT_RESUME &&
        (TickType_t)(xNow - xCtrl.xStateSince) >= (CTRL_RESUME_MS / portTICK_RATE_MS)) {
        vCtrlBackToScan();
        return;
    }
    if (xCtrl.eState == CTRL_STATE_WAIT_RESUME && xCtrl.xRedrawPending == pdFALSE) {
        vCtrlShowResumeLeft();
    }

    if (xCtrlIsMenuState() == pdTRUE && xCtrl.eState != CTRL_STATE_MENU_BUSY &&
        (TickType_t)(xNow - xCtrl.xStateSince) >= (CTRL_MENU_IDLE_MS / portTICK_RATE_MS)) {
        if (xCtrl.eState == CTRL_STATE_MENU_PIN && xCtrl.eMenuItem == CTRL_ITEM_ADD) {
            xTaskAS608SendCommand(AS608_CMD_DELETE_ID, xCtrl.usMenuId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        }
        vCtrlExitMenu();
        return;
    }

    if (xCtrl.xRedrawPending == pdTRUE &&
        (TickType_t)(xNow - xCtrl.xRedrawSince) >= (CTRL_MSG_MS / portTICK_RATE_MS)) {
        xCtrl.xRedrawPending = pdFALSE;
        vCtrlShowState();
    }
}

static TickType_t prvTicksToNextTimer(void)
{
    TickType_t xNow    = xTaskGetTickCount();
    TickType_t xWait   = pdMS_TO_TICKS(CTRL_WDT_WAKE_MS);
    TickType_t xSecond = (TickType_t)(1000U / portTICK_RATE_MS);
    TickType_t xLeft;

    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        xLeft = xCtrlTicksLeft(xCtrl.xLockSince, CTRL_LOCK_MS, xNow);
        return (xLeft == 0U) ? 0U : (TickType_t)(((xLeft - 1U) % xSecond) + 1U);
    }

    if (xCtrl.eState == CTRL_STATE_PIN) {
        xLeft = xCtrlTicksLeft(xCtrl.xStateSince, CTRL_PIN_IDLE_MS, xNow);
        if (xLeft < xWait) { xWait = xLeft; }
    } else if (xCtrl.eState == CTRL_STATE_WAIT_RESUME) {
        xLeft = xCtrlTicksLeft(xCtrl.xStateSince, CTRL_RESUME_MS, xNow);
        xLeft = (xLeft == 0U) ? 0U : (TickType_t)(((xLeft - 1U) % xSecond) + 1U);
        if (xLeft < xWait) { xWait = xLeft; }
    } else if (xCtrlIsMenuState() == pdTRUE && xCtrl.eState != CTRL_STATE_MENU_BUSY) {
        xLeft = xCtrlTicksLeft(xCtrl.xStateSince, CTRL_MENU_IDLE_MS, xNow);
        if (xLeft < xWait) { xWait = xLeft; }
    }

    if (xCtrl.ucDoorOpen != 0U) {
        int32_t lDoorLeft = (int32_t)(xCtrl.xDoorUntil - xNow);
        xLeft = (lDoorLeft > 0) ? (TickType_t)lDoorLeft : 0U;
        if (xLeft < xWait) { xWait = xLeft; }
    }

    if (xCtrl.ucRemoteCmd != 0U) {
        xLeft = xCtrlTicksLeft(xCtrl.xRemoteSince, CTRL_REMOTE_MS, xNow);
        if (xLeft < xWait) { xWait = xLeft; }
    }

    if (xCtrl.xRedrawPending == pdTRUE) {
        xLeft = xCtrlTicksLeft(xCtrl.xRedrawSince, CTRL_MSG_MS, xNow);
        if (xLeft < xWait) { xWait = xLeft; }
    }
    return xWait;
}

TickType_t xCtrlTicksLeft(TickType_t xSince, uint32_t ulMs, TickType_t xNow)
{
    TickType_t xElapsed = (TickType_t)(xNow - xSince);
    TickType_t xTotal   = (TickType_t)(ulMs / portTICK_RATE_MS);

    return (xElapsed >= xTotal) ? 0U : (TickType_t)(xTotal - xElapsed);
}

static void prvHandleComm(const Comm_Event *pxComm)
{
    switch (pxComm->type) {
    case COMM_EVT_LINK:
        xCtrl.ucLink = pxComm->link;
        if (xCtrl.ucLink == 0U) {
            xCtrl.ucWifi = 0U;
        }
        vCtrlShowStatus();
        break;

    case COMM_EVT_STATUS:
        xCtrl.ucWifi = pxComm->wifi;
        vCtrlShowStatus();
        break;

    case COMM_EVT_OTA_PREPARE:
        if (xCtrl.eState == CTRL_STATE_SCAN && xCtrl.ucRemoteCmd == 0U && xCtrl.ucRemoteLate == 0U &&
            pxComm->value > 0UL && pxComm->value <= COMM_APP_BYTES) {
            xTaskAS608SendCommand(AS608_CMD_PAUSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
            prvCloseDoor();
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            xCtrl.eState         = CTRL_STATE_OTA;
            xCtrl.xRedrawPending = pdFALSE;
            vCtrlShowState();
            if (xTaskCommOtaRespond(pxComm->sequence, pdTRUE) != pdPASS) {
                vCtrlBackToScan();
            }
        } else {
            (void)xTaskCommOtaRespond(pxComm->sequence, pdFALSE);
        }
        break;

    case COMM_EVT_OTA_ABORT:
        if (xCtrl.eState == CTRL_STATE_OTA) {
            vCtrlBackToScan();
            vCtrlLine(2, "HUY CAP NHAT FW");
            vCtrlShowTemp();
        }
        break;

    case COMM_EVT_COMMAND:
        prvRemote(pxComm);
        break;

    default:
        break;
    }
}

static void prvRemote(const Comm_Event *pxCmd)
{
    uint8_t ucStatus;

    if (xCtrl.ucRemoteCmd != 0U &&
        (TickType_t)(xTaskGetTickCount() - xCtrl.xRemoteSince) >= (CTRL_REMOTE_MS / portTICK_RATE_MS)) {
        prvRemoteGiveUp();
    }
    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        ucStatus = COMM_CMD_REJECT_LOCKED;
    } else if (xCtrl.eState != CTRL_STATE_SCAN || xCtrl.ucRemoteCmd != 0U || xCtrl.ucRemoteLate != 0U) {
        ucStatus = COMM_CMD_FAILED;
    } else if (pxCmd->cmd == COMM_CMD_OPEN_DOOR) {
        prvOpenDoor();
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        vCtrlLog(LOG_USER_NONE, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_OPEN, LOG_R_REMOTE_OPEN);
        vCtrlLine(2, "MO CUA TU XA");
        vCtrlLine(3, "");
        vCtrlLine(4, "");
        vCtrlShowTemp();
        ucStatus = COMM_CMD_DONE;
    } else if ((pxCmd->cmd == COMM_CMD_DELETE_USER || pxCmd->cmd == COMM_CMD_DELETE_FINGER) &&
               pxCmd->user < AS608_MAX_ID) {
        xCtrl.ucRemoteCmd     = pxCmd->cmd;
        xCtrl.usRemoteId      = pxCmd->user;
        xCtrl.ulRemoteCounter = pxCmd->value;
        xCtrl.xRemoteSince    = xTaskGetTickCount();
        xTaskAS608SendCommand(AS608_CMD_PAUSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        xTaskAS608SendCommand(AS608_CMD_DELETE_ID, xCtrl.usRemoteId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        return;
    } else {
        ucStatus = COMM_CMD_REJECT_INVALID;
    }
    (void)xTaskCommCommandResult(pxCmd->value, ucStatus);
}

static void prvRemoteEnd(uint8_t ucStatus)
{
    (void)xTaskCommCommandResult(xCtrl.ulRemoteCounter, ucStatus);
    xCtrl.ucRemoteCmd = 0U;
    if (xCtrl.eState == CTRL_STATE_SCAN) {
        xTaskAS608SendCommand(AS608_CMD_RESUME, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    }
}

static void prvRemoteGiveUp(void)
{
    xCtrl.ucRemoteLate = xCtrl.ucRemoteCmd;
    prvRemoteEnd(COMM_CMD_FAILED);
}

static BaseType_t prvRemoteLate(const AS608_Event *pxEvent)
{
    if (pxEvent->eType == AS608_EVT_RESUMED) {
        xCtrl.ucRemoteLate = 0U;
        return pdFALSE;
    }
    if (pxEvent->usId != xCtrl.usRemoteId ||
        (pxEvent->eType != AS608_EVT_DELETED &&
         (pxEvent->eType != AS608_EVT_ERROR || pxEvent->usValue == 0xFFU))) {
        return pdFALSE;
    }
    if (pxEvent->eType == AS608_EVT_DELETED) {
        if (xCtrl.ucRemoteLate == COMM_CMD_DELETE_USER && xCtrlClearPin(xCtrl.usRemoteId) != pdPASS) {
            (void)xTaskCommCommandResult(xCtrl.ulRemoteCounter, COMM_CMD_FAILED);
            xCtrl.ucRemoteLate = 0U;
            return pdTRUE;
        }
        vCtrlLog(xCtrl.usRemoteId, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_CLOSED,
                 (xCtrl.ucRemoteLate == COMM_CMD_DELETE_USER) ? LOG_R_REMOTE_DELETE : LOG_R_REMOTE_FINGER);
        xTaskAS608SendCommand(AS608_CMD_READ_INDEX, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        (void)xTaskCommCommandResult(xCtrl.ulRemoteCounter, COMM_CMD_DONE);
    }
    xCtrl.ucRemoteLate = 0U;
    return pdTRUE;
}

static void prvOpenDoor(void)
{
    xTaskServoSendCommand(SERVO_CMD_OPEN, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.ucDoorOpen = 1U;
    xCtrl.xDoorUntil = xTaskGetTickCount() + (TickType_t)(SERVO_HOLD_MS_DEFAULT / portTICK_RATE_MS);
}

static void prvCloseDoor(void)
{
    xTaskServoSendCommand(SERVO_CMD_CLOSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.ucDoorOpen = 0U;
    xCtrl.xDoorUntil = xTaskGetTickCount();
}

BaseType_t xCtrlClearPin(uint16_t usId)
{
    char    cOld[CTRL_PIN_LEN];
    uint8_t i;

    if (usId < FLASH_STORE_MAX_PIN && xCtrl.cPins[usId][0] != FLASH_STORE_PIN_EMPTY) {
        for (i = 0U; i < CTRL_PIN_LEN; i++) {
            cOld[i] = xCtrl.cPins[usId][i];
            xCtrl.cPins[usId][i] = FLASH_STORE_PIN_EMPTY;
        }
        if (xFlashStoreSavePins(xCtrl.cPins) != pdPASS) {
            for (i = 0U; i < CTRL_PIN_LEN; i++) {
                xCtrl.cPins[usId][i] = cOld[i];
            }
            return pdFAIL;
        }
    }
    return pdPASS;
}

static void prvReportStatus(void)
{
    uint8_t ucLock = COMM_LOCK_NORMAL;

    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        ucLock = COMM_LOCK_LOCKED;
    } else if (xCtrl.eState == CTRL_STATE_OTA) {
        ucLock = COMM_LOCK_OTA;
    }
    vTaskCommSetDoor(ucLock, xCtrl.xLockSince + (TickType_t)(CTRL_LOCK_MS / portTICK_RATE_MS),
                     xCtrl.ucDoorOpen, xCtrl.xDoorUntil,
                     (xCtrl.ucSensorOk == 1U) ? 1U : 0U, xCtrl.usSensorCount);
}
