/**
  ******************************************************************************
  * @file    ctrl_menu.c
  * @brief   Menu quản lý của khóa cửa: thêm, xóa, đăng ký lại, tra vân tay và đổi PIN.
  *          Vân tay luôn tạm dừng trong suốt thời gian ở menu.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "ctrl_internal.h"

/* Private function prototypes -----------------------------------------------*/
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

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Kiểm tra có đang ở trong menu hay không.
  * @param  None
  * @retval pdTRUE nếu đang ở menu, pdFALSE nếu không.
  */
BaseType_t xCtrlIsMenuState(void)
{
    return (xCtrl.eState >= CTRL_STATE_MENU_AUTH) ? pdTRUE : pdFALSE;
}

/**
  * @brief  Vào menu: dừng quét vân tay và hỏi PIN admin.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Thoát menu, về màn quét vân tay.
  * @param  None
  * @retval None
  */
void vCtrlExitMenu(void)
{
    xCtrl.eMenuItem = CTRL_ITEM_NONE;
    vCtrlBackToScan();
}

/**
  * @brief  Về menu chính.
  * @param  None
  * @retval None
  */
void vCtrlMenuMain(void)
{
    xCtrl.eState         = CTRL_STATE_MENU_MAIN;
    xCtrl.eMenuItem      = CTRL_ITEM_NONE;
    xCtrl.ucPinLen       = 0U;
    xCtrl.xStateSince    = xTaskGetTickCount();
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowMenu();
}

/**
  * @brief  Chuyển phím đến hàm xử lý của trạng thái menu hiện tại.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
void vCtrlHandleMenuKey(char cKey)
{
    /* Phím D chỉ có tác dụng thoát ở màn nhập PIN admin */
    if (cKey == KEYPAD_KEY_MENU) {
        if (xCtrl.eState == CTRL_STATE_MENU_AUTH) {
            vCtrlExitMenu();
        }
        return;
    }
    xCtrl.xStateSince = xTaskGetTickCount(); /* Có bấm phím: tính lại thời gian chờ */

    /* Đang hiện kết quả: phím đầu tiên chỉ tắt thông báo và hiện lại menu */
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
        /* Hủy việc đang chờ đặt tay */
        if (cKey == CTRL_KEY_BACK && xCtrl.xWaitIndex == pdFALSE &&
            xCtrl.eMenuItem != CTRL_ITEM_DELETE && xCtrl.eMenuItem != CTRL_ITEM_UNDO_ADD) {
            xTaskAS608SendCommand(AS608_CMD_CANCEL, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        }
        break;
    default:
        break;
    }
}

/**
  * @brief  Nhập PIN admin để vào menu.
  * @note   Ở màn này phím B là 1 ký tự có thể có trong PIN, không phải phím thoát.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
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
    /* So sánh đủ 4 phím, không dừng sớm, để thời gian không lộ phím đúng */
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

    /* Sai PIN admin tính chung với số lần sai PIN mở cửa */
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

/**
  * @brief  Chọn mục trong menu chính.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
static void prvMenuKeyMain(char cKey)
{
    if (cKey == CTRL_KEY_BACK) {
        vCtrlExitMenu();
        return;
    }

    switch (cKey) {
    case '1': /* Thêm người */
        xCtrl.eMenuItem = CTRL_ITEM_ADD;
        xCtrl.eState    = CTRL_STATE_MENU_BUSY;
        xTaskAS608SendCommand(AS608_CMD_ENROLL, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        break;
    case '4': /* Tra vân tay */
        xCtrl.eMenuItem = CTRL_ITEM_LOOKUP;
        xCtrl.eState    = CTRL_STATE_MENU_BUSY;
        xTaskAS608SendCommand(AS608_CMD_LOOKUP, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        break;
    case '2': /* Xóa người */
        prvMenuStartList(CTRL_ITEM_DELETE);
        return;
    case '3': /* Đăng ký lại vân tay */
        prvMenuStartList(CTRL_ITEM_REENROLL);
        return;
    case '5': /* Đổi PIN */
        prvMenuStartList(CTRL_ITEM_CHANGE_PIN);
        return;
    case '0': /* Phím ẩn: xem heap và stack */
        vCtrlShowDiag();
        return;
#ifdef COMM_BENCH
    case '9': /* Phím ẩn: đo thời gian đóng gói */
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

/**
  * @brief  Yêu cầu AS608 đọc danh sách ID trước khi cho chọn.
  * @param  eItem: mục menu cần chọn ID: xóa, đăng ký lại hoặc đổi PIN.
  * @retval None
  */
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

/**
  * @brief  Chọn ID trong danh sách: A lên, B xuống, # chọn, C quay lại.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
static void prvMenuKeyList(char cKey)
{
    if (cKey == CTRL_KEY_UP) {
        if (xCtrl.usListPos > 0U) {
            xCtrl.usListPos--;
            /* Cuộn lên khi vị trí chọn vượt khỏi dòng đầu */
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
            /* Cuộn xuống khi vị trí chọn vượt khỏi dòng cuối */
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
    /* Đã chọn ID: chuyển sang bước tiếp theo của mục menu */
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

/**
  * @brief  Lấy số ID cần xét của danh sách.
  * @param  None
  * @retval 32 khi đổi PIN (chỉ ID 0..31 có PIN), 300 với các mục khác.
  */
static uint16_t prvListLimit(void)
{
    return (xCtrl.eMenuItem == CTRL_ITEM_CHANGE_PIN) ? (uint16_t)FLASH_STORE_MAX_PIN : (uint16_t)AS608_MAX_ID;
}

/**
  * @brief  Kiểm tra ID có nằm trong danh sách hay không.
  * @param  usId: ID cần kiểm tra.
  * @retval pdTRUE nếu ID có vân tay hoặc có PIN, pdFALSE nếu không.
  */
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

/**
  * @brief  Đếm số ID trong danh sách.
  * @param  None
  * @retval Số ID.
  */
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

/**
  * @brief  Lấy ID tại 1 vị trí trong danh sách.
  * @param  usOrder: vị trí, tính từ 0
  * @param  pusId: ID tại vị trí đó, chỉ hợp lệ khi trả về pdTRUE.
  * @retval pdTRUE nếu có, pdFALSE nếu vượt quá cuối danh sách.
  */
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

/**
  * @brief  Xác nhận xóa người: # đồng ý, B hủy.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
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

/**
  * @brief  Nhập PIN mới gồm 4 chữ số: C xóa, B hủy.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
static void prvMenuKeyPin(char cKey)
{
    char    cOld[CTRL_PIN_LEN];
    uint8_t i;

    if (cKey == CTRL_KEY_BACK) {
        /* Người mới bắt buộc có PIN: hủy thì xóa luôn vân tay vừa đăng ký */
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

    /* PIN dùng để biết ai mở cửa nên không được trùng nhau */
    if (prvPinUsedByOther(xCtrl.cPinBuf, xCtrl.usMenuId) == pdTRUE) {
        xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
        vCtrlShowMenu();
        vCtrlLine(4, "PIN DA CO NGUOI DUNG");
        return;
    }

    /* Lưu flash, nếu lỗi thì trả lại PIN cũ trong RAM */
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

/**
  * @brief  Hủy thêm người: xóa vân tay vừa đăng ký.
  * @param  None
  * @retval None
  */
static void prvMenuUndoAdd(void)
{
    xTaskBuzzerPlay(BUZZER_SOUND_DENIED, 0);
    xCtrl.eMenuItem = CTRL_ITEM_UNDO_ADD;
    xCtrl.eState    = CTRL_STATE_MENU_BUSY;
    xTaskAS608SendCommand(AS608_CMD_DELETE_ID, xCtrl.usMenuId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    vCtrlShowMenu();
}

/**
  * @brief  Kiểm tra PIN đã thuộc về người khác hay chưa.
  * @param  pcPin: PIN cần kiểm tra
  * @param  usId: ID đang đặt PIN.
  * @retval pdTRUE nếu đã có người khác dùng, pdFALSE nếu chưa.
  */
static BaseType_t prvPinUsedByOther(const char *pcPin, uint16_t usId)
{
    uint16_t usOwner;

    if (xCtrlFindPin(pcPin, &usOwner) == pdTRUE && usOwner != usId) {
        return pdTRUE;
    }
    return pdFALSE;
}

/**
  * @brief  Xử lý sự kiện của AS608 khi đang ở menu.
  * @param  pxEvent: sự kiện nhận được.
  * @retval None
  */
void vCtrlHandleMenuEvent(const AS608_Event *pxEvent)
{
    if (pxEvent->eType == AS608_EVT_READY) {
        xCtrl.ucSensorOk    = 1U;
        xCtrl.usSensorCount = pxEvent->usId;
        vCtrlShowStatus();
        return;
    }
    /* Không chờ AS608 thì bỏ qua (PAUSED, RESUMED...) */
    if (xCtrl.eState != CTRL_STATE_MENU_BUSY) {
        return;
    }

    switch (pxEvent->eType) {
    case AS608_EVT_INDEX_READY: /* Đã có danh sách ID: đếm và hiện danh sách */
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

    case AS608_EVT_ENROLL_OK: /* Đăng ký vân tay xong */
        if (xCtrl.eMenuItem == CTRL_ITEM_ADD) {
            xCtrl.usMenuId = pxEvent->usId;
            xCtrl.usSensorCount++;
            vCtrlShowStatus();
            /* Hết chỗ lưu PIN: không nhận thêm người */
            if (xCtrl.usMenuId >= FLASH_STORE_MAX_PIN) {
                prvMenuUndoAdd();
                return;
            }
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            /* Có vân tay rồi, tiếp tục đặt PIN */
            xCtrl.eState      = CTRL_STATE_MENU_PIN;
            xCtrl.ucPinLen    = 0U;
            xCtrl.xStateSince = xTaskGetTickCount();
            vCtrlShowMenu();
        } else {
            /* ID này trước đó chỉ có PIN nên số mẫu tăng thêm 1 */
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

    case AS608_EVT_DELETED: /* Đã xóa vân tay: tiếp tục xóa PIN */
        /* Chỉ giảm số mẫu khi ID đó thật sự có vân tay */
        if (xCtrl.eMenuItem == CTRL_ITEM_UNDO_ADD || xTaskAS608HasId(pxEvent->usId) == pdTRUE) {
            if (xCtrl.usSensorCount > 0U) {
                xCtrl.usSensorCount--;
            }
        }
        vCtrlShowStatus();
        /* Hủy thêm người: chưa có PIN nên không phải xóa */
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

/**
  * @brief  Kết thúc 1 việc, về trạng thái menu chính nhưng chưa vẽ menu.
  * @note   Bên gọi ghi kết quả lên dòng 2. Menu hiện lại sau CTRL_MSG_MS hoặc khi bấm phím.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Hướng dẫn người dùng theo từng bước đăng ký vân tay.
  * @param  pxEvent: sự kiện AS608_EVT_ENROLL_STEP.
  * @retval None
  */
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
