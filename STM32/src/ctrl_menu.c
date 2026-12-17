#include "ctrl_internal.h"

static void       prvMenuKeyAuth(char cKey);
static void       prvMenuKeyMain(char cKey);
static void       prvMenuKeyList(char cKey);
static void       prvMenuKeyConfirm(char cKey);
static void       prvMenuKeyPin(char cKey);
static void       prvMenuStartList(Ctrl_MenuItem eItem);
static uint16_t   prvListLimit(void);
static BaseType_t prvListHasId(uint16_t usId);
static uint16_t   prvListCount(void);
static void       prvMenuUndoAdd(void);
static BaseType_t prvPinUsedByOther(const char *pcPin, uint16_t usId);
static void       prvMenuStep(const AS608_Event *pxEvent);

BaseType_t xCtrlIsMenuState(void)
{
    return (xCtrl.eState >= CTRL_STATE_MENU_AUTH) ? pdTRUE : pdFALSE;
}

void vCtrlEnterMenu(void)
{
    if (xCtrl.eState == CTRL_STATE_SCAN) {
        xTaskAS608SendCommand(AS608_CMD_PAUSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    }
    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    xCtrl.eState         = CTRL_STATE_MENU_AUTH;
    xCtrl.eMenuItem      = CTRL_ITEM_NONE;
    xCtrl.ucPinLen       = 0U;
    xCtrl.xStateSince    = xTaskGetTickCount();
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowMenu();
}

void vCtrlExitMenu(void)
{
    xCtrl.eMenuItem = CTRL_ITEM_NONE;
    vCtrlBackToScan();
}

void vCtrlMenuMain(void)
{
    xCtrl.eState         = CTRL_STATE_MENU_MAIN;
    xCtrl.eMenuItem      = CTRL_ITEM_NONE;
    xCtrl.ucPinLen       = 0U;
    xCtrl.xStateSince    = xTaskGetTickCount();
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowMenu();
}

void vCtrlHandleMenuKey(char cKey)
{
    if (cKey == KEYPAD_KEY_MENU) {
        if (xCtrl.eState == CTRL_STATE_MENU_AUTH) {
            vCtrlExitMenu();
        }
        return;
    }
    xCtrl.xStateSince = xTaskGetTickCount();

    if (xCtrl.eState == CTRL_STATE_MENU_MAIN && xCtrl.xRedrawPending == pdTRUE) {
        xCtrl.xRedrawPending = pdFALSE;
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlShowMenu();
        return;
    }

    switch (xCtrl.eState) {
    case CTRL_STATE_MENU_AUTH:    prvMenuKeyAuth(cKey);    break;
    case CTRL_STATE_MENU_MAIN:    prvMenuKeyMain(cKey);    break;
    case CTRL_STATE_MENU_LIST:    prvMenuKeyList(cKey);    break;
    case CTRL_STATE_MENU_CONFIRM: prvMenuKeyConfirm(cKey); break;
    case CTRL_STATE_MENU_PIN:     prvMenuKeyPin(cKey);     break;
    case CTRL_STATE_MENU_BUSY:
        if (cKey == CTRL_KEY_BACK && xCtrl.xWaitIndex == pdFALSE &&
            xCtrl.eMenuItem != CTRL_ITEM_DELETE && xCtrl.eMenuItem != CTRL_ITEM_UNDO_ADD) {
            xTaskAS608SendCommand(AS608_CMD_CANCEL, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        }
        break;
    default:
        break;
    }
}

static void prvMenuKeyAuth(char cKey)
{
    uint8_t i;
    uint8_t ucDiff = 0U;

    if (cKey == CTRL_KEY_CLEAR) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        xCtrl.ucPinLen = 0U;
        vCtrlShowMenu();
        return;
    }

    xCtrl.cPinBuf[xCtrl.ucPinLen++] = cKey;
    if (xCtrl.ucPinLen < CTRL_PIN_LEN) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlShowMenu();
        return;
    }

    xCtrl.ucPinLen = 0U;
    for (i = 0U; i < CTRL_PIN_LEN; i++) {
        ucDiff |= (uint8_t)(xCtrl.cPinBuf[i] ^ CTRL_ADMIN_PIN[i]);
    }
    if (ucDiff == 0U) {
        xCtrl.ucPinFail = 0U;
        xFlashStoreSetPinFails(0);
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        vCtrlMenuMain();
        return;
    }

    xCtrl.ucPinFail++;
    xFlashStoreSetPinFails(xCtrl.ucPinFail);
    vCtrlLog(LOG_USER_NONE, LOG_M_PIN, LOG_RES_FAIL, LOG_DOOR_CLOSED, LOG_R_ADMIN_FAIL);
    if (xCtrl.ucPinFail >= CTRL_MAX_PIN_FAIL) {
        vCtrlEnterLock(LOG_R_LOCK);
        return;
    }
    xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
    vCtrlShowMenu();
}

static void prvMenuKeyMain(char cKey)
{
    if (cKey == CTRL_KEY_BACK) {
        vCtrlExitMenu();
        return;
    }

    switch (cKey) {
    case '1':
        xCtrl.eMenuItem = CTRL_ITEM_ADD;
        xCtrl.eState    = CTRL_STATE_MENU_BUSY;
        xTaskAS608SendCommand(AS608_CMD_ENROLL, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        break;
    case '4':
        xCtrl.eMenuItem = CTRL_ITEM_LOOKUP;
        xCtrl.eState    = CTRL_STATE_MENU_BUSY;
        xTaskAS608SendCommand(AS608_CMD_LOOKUP, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        break;
    case '2':
        prvMenuStartList(CTRL_ITEM_DELETE);
        return;
    case '3':
        prvMenuStartList(CTRL_ITEM_REENROLL);
        return;
    case '5':
        prvMenuStartList(CTRL_ITEM_CHANGE_PIN);
        return;
    case '0':
        vCtrlShowDiag();
        return;
#ifdef COMM_BENCH
    case '9':
        vCtrlShowBench();
        return;
#endif
    default:
        return;
    }

    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowMenu();
}

static void prvMenuStartList(Ctrl_MenuItem eItem)
{
    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    xCtrl.eMenuItem      = eItem;
    xCtrl.eState         = CTRL_STATE_MENU_BUSY;
    xCtrl.xWaitIndex     = pdTRUE;
    xCtrl.xRedrawPending = pdFALSE;
    xTaskAS608SendCommand(AS608_CMD_READ_INDEX, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    vCtrlShowMenu();
}

static void prvMenuKeyList(char cKey)
{
    if (cKey == CTRL_KEY_UP) {
        if (xCtrl.usListPos > 0U) {
            xCtrl.usListPos--;
            if (xCtrl.usListPos < xCtrl.usListTop) {
                xCtrl.usListTop = xCtrl.usListPos;
            }
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            vCtrlShowList();
        }
        return;
    }
    if (cKey == CTRL_KEY_DOWN) {
        if (xCtrl.usListPos + 1U < xCtrl.usListCount) {
            xCtrl.usListPos++;
            if (xCtrl.usListPos >= xCtrl.usListTop + CTRL_LIST_ROWS) {
                xCtrl.usListTop = (uint16_t)(xCtrl.usListPos - (CTRL_LIST_ROWS - 1U));
            }
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            vCtrlShowList();
        }
        return;
    }
    if (cKey == CTRL_KEY_CLEAR) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlMenuMain();
        return;
    }
    if (cKey != CTRL_KEY_OK || xCtrlListIdAt(xCtrl.usListPos, &xCtrl.usMenuId) != pdTRUE) {
        return;
    }

    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    if (xCtrl.eMenuItem == CTRL_ITEM_DELETE) {
        xCtrl.eState = CTRL_STATE_MENU_CONFIRM;
    } else if (xCtrl.eMenuItem == CTRL_ITEM_REENROLL) {
        xCtrl.eState = CTRL_STATE_MENU_BUSY;
        xTaskAS608SendCommand(AS608_CMD_REENROLL, xCtrl.usMenuId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    } else {
        xCtrl.eState   = CTRL_STATE_MENU_PIN;
        xCtrl.ucPinLen = 0U;
    }
    vCtrlShowMenu();
}

static uint16_t prvListLimit(void)
{
    return (xCtrl.eMenuItem == CTRL_ITEM_CHANGE_PIN) ? (uint16_t)FLASH_STORE_MAX_PIN : (uint16_t)AS608_MAX_ID;
}

static BaseType_t prvListHasId(uint16_t usId)
{
    if (xTaskAS608HasId(usId) == pdTRUE) {
        return pdTRUE;
    }
    if (usId < FLASH_STORE_MAX_PIN && xCtrl.cPins[usId][0] != FLASH_STORE_PIN_EMPTY) {
        return pdTRUE;
    }
    return pdFALSE;
}

static uint16_t prvListCount(void)
{
    uint16_t usId;
    uint16_t usCount = 0U;
    uint16_t usLimit = prvListLimit();

    for (usId = 0U; usId < usLimit; usId++) {
        if (prvListHasId(usId) == pdTRUE) {
            usCount++;
        }
    }
    return usCount;
}

BaseType_t xCtrlListIdAt(uint16_t usOrder, uint16_t *pusId)
{
    uint16_t usId;
    uint16_t usLimit = prvListLimit();

    for (usId = 0U; usId < usLimit; usId++) {
        if (prvListHasId(usId) == pdTRUE) {
            if (usOrder == 0U) {
                *pusId = usId;
                return pdTRUE;
            }
            usOrder--;
        }
    }
    return pdFALSE;
}

static void prvMenuKeyConfirm(char cKey)
{
    if (cKey == CTRL_KEY_OK) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        xCtrl.eState = CTRL_STATE_MENU_BUSY;
        xTaskAS608SendCommand(AS608_CMD_DELETE_ID, xCtrl.usMenuId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        vCtrlShowMenu();
    } else if (cKey == CTRL_KEY_BACK) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlMenuMain();
    }
}

static void prvMenuKeyPin(char cKey)
{
    char    cOld[CTRL_PIN_LEN];
    uint8_t i;

    if (cKey == CTRL_KEY_BACK) {
        if (xCtrl.eMenuItem == CTRL_ITEM_ADD) {
            prvMenuUndoAdd();
        } else {
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            vCtrlMenuMain();
        }
        return;
    }
    if (cKey == CTRL_KEY_CLEAR) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        xCtrl.ucPinLen = 0U;
        vCtrlShowMenu();
        return;
    }
    if (cKey < '0' || cKey > '9') {
        return;
    }

    xCtrl.cPinBuf[xCtrl.ucPinLen++] = cKey;
    if (xCtrl.ucPinLen < CTRL_PIN_LEN) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlShowMenu();
        return;
    }
    xCtrl.ucPinLen = 0U;

    if (prvPinUsedByOther(xCtrl.cPinBuf, xCtrl.usMenuId) == pdTRUE) {
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlShowMenu();
        vCtrlLine(4, "PIN DA CO NGUOI DUNG");
        return;
    }

    for (i = 0U; i < CTRL_PIN_LEN; i++) {
        cOld[i] = xCtrl.cPins[xCtrl.usMenuId][i];
        xCtrl.cPins[xCtrl.usMenuId][i] = xCtrl.cPinBuf[i];
    }
    if (xFlashStoreSavePins(xCtrl.cPins) != pdPASS) {
        for (i = 0U; i < CTRL_PIN_LEN; i++) {
            xCtrl.cPins[xCtrl.usMenuId][i] = cOld[i];
        }
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlMenuDone();
        vCtrlLine(2, "LOI GHI FLASH");
        return;
    }

    xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
    vCtrlLog(xCtrl.usMenuId, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_CLOSED,
             (xCtrl.eMenuItem == CTRL_ITEM_ADD) ? LOG_R_ADD : LOG_R_CHANGE_PIN);
    vCtrlMenuDone();
    vCtrlLineNumber(2, "DA LUU PIN ID ", xCtrl.usMenuId, "");
}

static void prvMenuUndoAdd(void)
{
    xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
    xCtrl.eMenuItem = CTRL_ITEM_UNDO_ADD;
    xCtrl.eState    = CTRL_STATE_MENU_BUSY;
    xTaskAS608SendCommand(AS608_CMD_DELETE_ID, xCtrl.usMenuId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    vCtrlShowMenu();
}

static BaseType_t prvPinUsedByOther(const char *pcPin, uint16_t usId)
{
    uint16_t usOwner;

    if (xCtrlFindPin(pcPin, &usOwner) == pdTRUE && usOwner != usId) {
        return pdTRUE;
    }
    return pdFALSE;
}

void vCtrlHandleMenuEvent(const AS608_Event *pxEvent)
{
    if (pxEvent->eType == AS608_EVT_READY) {
        xCtrl.ucSensorOk    = 1U;
        xCtrl.usSensorCount = pxEvent->usId;
        vCtrlShowStatus();
        return;
    }
    if (xCtrl.eState != CTRL_STATE_MENU_BUSY) {
        return;
    }

    switch (pxEvent->eType) {
    case AS608_EVT_INDEX_READY:
        if (xCtrl.xWaitIndex == pdFALSE) {
            break;
        }
        xCtrl.xWaitIndex    = pdFALSE;
        xCtrl.usSensorCount = pxEvent->usId;
        vCtrlShowStatus();
        xCtrl.usListCount = prvListCount();
        if (xCtrl.usListCount == 0U) {
            xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
            vCtrlMenuDone();
            vCtrlLine(2, "CHUA CO AI");
            break;
        }
        xCtrl.eState      = CTRL_STATE_MENU_LIST;
        xCtrl.usListPos   = 0U;
        xCtrl.usListTop   = 0U;
        xCtrl.xStateSince = xTaskGetTickCount();
        vCtrlShowMenu();
        break;

    case AS608_EVT_ENROLL_STEP:
        prvMenuStep(pxEvent);
        break;

    case AS608_EVT_BAD_IMAGE:
        vCtrlLine(4, "ANH XAU - DAT LAI");
        break;

    case AS608_EVT_ENROLL_OK:
        if (xCtrl.eMenuItem == CTRL_ITEM_ADD) {
            xCtrl.usMenuId = pxEvent->usId;
            xCtrl.usSensorCount++;
            vCtrlShowStatus();
            if (xCtrl.usMenuId >= FLASH_STORE_MAX_PIN) {
                prvMenuUndoAdd();
                return;
            }
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            xCtrl.eState      = CTRL_STATE_MENU_PIN;
            xCtrl.ucPinLen    = 0U;
            xCtrl.xStateSince = xTaskGetTickCount();
            vCtrlShowMenu();
        } else {
            if (pxEvent->usId < AS608_MAX_ID &&
                xTaskAS608HasId(pxEvent->usId) == pdFALSE) {
                xCtrl.usSensorCount++;
                vCtrlShowStatus();
            }
            xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
            vCtrlLog(pxEvent->usId, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_CLOSED, LOG_R_REENROLL);
            vCtrlMenuDone();
            vCtrlLineNumber(2, "XONG VAN TAY ID ", pxEvent->usId, "");
        }
        break;

    case AS608_EVT_ENROLL_FAIL:
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlMenuDone();
        if (pxEvent->usValue == AS608_FAIL_FULL) {
            vCtrlLine(2, "BO NHO VAN TAY DAY");
        } else if (pxEvent->usValue == AS608_FAIL_MISMATCH) {
            vCtrlLine(2, "2 LAN DAT KHONG KHOP");
        } else {
            vCtrlLine(2, "DANG KY LOI");
        }
        break;

    case AS608_EVT_DUPLICATE:
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlMenuDone();
        vCtrlLineNumber(2, "TRUNG VOI ID ", pxEvent->usId, "");
        break;

    case AS608_EVT_LOOKUP_RESULT:
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        vCtrlMenuDone();
        vCtrlLineNumber(2, "TRA: ID ", pxEvent->usId, "");
        if (pxEvent->usId < FLASH_STORE_MAX_PIN && xCtrl.cPins[pxEvent->usId][0] != FLASH_STORE_PIN_EMPTY) {
            vCtrlLine(3, "DA CO PIN");
        } else {
            vCtrlLine(3, "CHUA CO PIN");
        }
        vCtrlShowWho(4, pxEvent->usId);
        break;

    case AS608_EVT_NOT_FOUND:
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlMenuDone();
        vCtrlLine(2, "KHONG CO TRONG MAY");
        break;

    case AS608_EVT_DELETED:
        if (xCtrl.eMenuItem == CTRL_ITEM_UNDO_ADD || xTaskAS608HasId(pxEvent->usId) == pdTRUE) {
            if (xCtrl.usSensorCount > 0U) {
                xCtrl.usSensorCount--;
            }
        }
        vCtrlShowStatus();
        if (xCtrl.eMenuItem == CTRL_ITEM_UNDO_ADD) {
            vCtrlMenuDone();
            vCtrlLine(2, (xCtrl.usMenuId >= FLASH_STORE_MAX_PIN) ? "DA DU 32 NGUOI" : "DA HUY THEM NGUOI");
            break;
        }
        if (xCtrlClearPin(pxEvent->usId) != pdPASS) {
            xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
            vCtrlMenuDone();
            vCtrlLine(2, "LOI GHI FLASH");
            break;
        }
        xTaskBuzzerPlay(BUZZER_SOUND_GRANTED, 0);
        vCtrlLog(pxEvent->usId, LOG_M_SYSTEM, LOG_RES_OK, LOG_DOOR_CLOSED, LOG_R_DELETE);
        vCtrlMenuDone();
        vCtrlLineNumber(2, "DA XOA ID ", pxEvent->usId, "");
        break;

    case AS608_EVT_CANCELLED:
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlMenuDone();
        vCtrlLine(2, "DA HUY");
        break;

    case AS608_EVT_TIMEOUT:
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlMenuDone();
        vCtrlLine(2, "HET GIO DAT TAY");
        break;

    case AS608_EVT_ERROR:
        xCtrl.ucSensorOk = 0U;
        vCtrlShowStatus();
        xCtrl.xWaitIndex = pdFALSE;
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlMenuDone();
        vCtrlLine(2, "LOI CAM BIEN");
        break;

    default:
        break;
    }
}

void vCtrlMenuDone(void)
{
    xCtrl.eState      = CTRL_STATE_MENU_MAIN;
    xCtrl.eMenuItem   = CTRL_ITEM_NONE;
    xCtrl.ucPinLen    = 0U;
    xCtrl.xStateSince = xTaskGetTickCount();
    vCtrlLine(3, "");
    vCtrlLine(4, "");
    vCtrlLine(5, "");
    vCtrlLine(6, "PHIM BAT KY: VE MENU");
    vCtrlShowTemp();
}

static void prvMenuStep(const AS608_Event *pxEvent)
{
    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    vCtrlLineNumber(2, (xCtrl.eMenuItem == CTRL_ITEM_ADD) ? "THEM NGUOI ID " : "LAM LAI ID ", pxEvent->usId, "");
    if (pxEvent->usValue == AS608_STEP_PLACE_1) {
        vCtrlLine(3, "DAT NGON TAY");
    } else if (pxEvent->usValue == AS608_STEP_REMOVE) {
        vCtrlLine(3, "NHAC TAY RA");
    } else {
        vCtrlLine(3, "DAT LAI NGON DO");
    }
    vCtrlLine(4, "");
}
