/**
  ******************************************************************************
  * @file    task_control.c
  * @brief   Task điều khiển: nhận phím, kết quả vân tay và lệnh từ xa, quyết định mở cửa.
  *          Luồng chính:
  *          - Quét vân tay: đúng thì mở cửa, sai 3 lần thì chuyển sang nhập PIN.
  *          - Nhập PIN: đúng thì mở cửa, sai 3 lần thì khóa tạm 5 phút.
  *          - Khóa tạm: chỉ nhận PIN admin. Trạng thái khóa được lưu flash nên mất điện
  *            rồi có lại thì vẫn khóa đủ 5 phút.
  *          Task này chỉ gọi API của các task khác, không gọi trực tiếp driver linh kiện.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "ctrl_internal.h"
#include "task_led.h"

_Static_assert(sizeof(CTRL_ADMIN_PIN) == CTRL_PIN_LEN + 1, "CTRL_ADMIN_PIN phai dung 4 phim");

/* Private variables ---------------------------------------------------------*/
Ctrl_Context xCtrl = { /*!< Dữ liệu dùng chung với ctrl_menu.c và ctrl_ui.c */
    .usLockShownSec = 0xFFFFU,
    .ucSensorOk     = 2U
};

static QueueSetHandle_t xEventSet   = NULL; /*!< Gom 3 hàng đợi dưới đây để chờ cùng lúc */
static QueueHandle_t    xKeyQueue   = NULL; /*!< Phím bấm */
static QueueHandle_t    xAs608Queue = NULL; /*!< Sự kiện của AS608 */
static QueueHandle_t    xCommQueue  = NULL; /*!< Sự kiện của task Comm, NULL nếu task này không chạy */

/* Private function prototypes -----------------------------------------------*/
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

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Tạo task điều khiển và Queue Set gom các nguồn sự kiện.
  * @note   Gọi sau khi đã tạo các task khác và trước vTaskStartScheduler(),
  *   vì hàng đợi phải còn rỗng khi thêm vào Queue Set.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu thiếu hàng đợi hoặc hết heap.
  */
BaseType_t xTaskControlCreate(UBaseType_t uxPriority)
{
    UBaseType_t uxLen;

    xKeyQueue   = xTaskKeypadQueue();
    xAs608Queue = xTaskAS608EventQueue();
    xCommQueue  = xTaskCommEventQueue();
    if (xKeyQueue == NULL || xAs608Queue == NULL) {
        return pdFAIL;
    }
    /* Hàng đợi còn rỗng nên số chỗ trống bằng độ dài của nó */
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

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: chờ sự kiện, xử lý rồi kiểm tra các mốc thời gian.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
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

    /* Lần trước mất điện khi đang khóa hoặc đã sai đủ số lần: khóa lại từ đầu.
       Đặt sẵn ucAdminFail tối đa để không thể tắt nguồn rồi dò tiếp PIN admin. */
    xCtrl.ucPinFail = ucFlashStoreGetPinFails();
    if (xFlashStoreIsLocked() == pdTRUE || xCtrl.ucPinFail >= CTRL_MAX_PIN_FAIL) {
        xCtrl.ucAdminFail = CTRL_MAX_ADMIN_FAIL;
        vCtrlEnterLock(LOG_R_LOCK_BOOT);
    } else {
        vCtrlShowState();
    }

    vTaskLedWatch(LED_WDT_CTRL); /* Từ đây task LED giám sát task này */

    for (;;)
    {
        vTaskLedHeartbeat(LED_WDT_CTRL);
        /* Blocked đến khi có sự kiện hoặc đến mốc thời gian gần nhất */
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

/**
  * @brief  Xử lý 1 phím theo trạng thái hiện tại.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
static void prvHandleKey(char cKey)
{
    /* Không nhận phím khi đang cập nhật firmware hoặc đang xóa từ xa */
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
    /* Các phím còn lại chỉ có tác dụng ở màn nhập PIN */
    if (xCtrl.eState != CTRL_STATE_PIN) {
        return;
    }
    if (cKey == CTRL_KEY_BACK) {
        xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
        vCtrlBackToScan();
        return;
    }

    xCtrl.xStateSince = xTaskGetTickCount(); /* Có bấm phím: tính lại thời gian chờ */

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

/**
  * @brief  So PIN vừa nhập với bảng PIN: đúng thì mở cửa, sai 3 lần thì khóa.
  * @param  None
  * @retval None
  */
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

    /* Lưu số lần sai trước khi báo, để rút nguồn cũng không xóa được */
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

/**
  * @brief  Xử lý phím khi đang khóa tạm: chỉ nhận PIN admin.
  * @param  cKey: phím vừa bấm.
  * @retval None
  */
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
    /* So sánh đủ 4 phím, không dừng sớm, để thời gian không lộ phím đúng */
    for (i = 0U; i < CTRL_PIN_LEN; i++) {
        ucDiff |= (uint8_t)(xCtrl.cPinBuf[i] ^ CTRL_ADMIN_PIN[i]);
    }
    /* Admin chỉ mở khóa hệ thống, không mở cửa */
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

/**
  * @brief  Bắt đầu khóa tạm hoặc khóa lại từ đầu.
  * @param  ucReason: lý do ghi vào log: LOG_R_LOCK, LOG_R_LOCK_RESTART hoặc LOG_R_LOCK_BOOT.
  * @retval None
  */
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

/**
  * @brief  Kết thúc khóa tạm và quét vân tay trở lại.
  * @param  ucReason: lý do ghi vào log: LOG_R_ADMIN_UNLOCK hoặc LOG_R_LOCK_TIMEOUT.
  * @retval None
  */
static void prvUnlock(uint8_t ucReason)
{
    vCtrlLog(LOG_USER_NONE, (ucReason == LOG_R_ADMIN_UNLOCK) ? LOG_M_PIN : LOG_M_SYSTEM,
             LOG_RES_OK, LOG_DOOR_CLOSED, ucReason);
    /* Ghi flash trước khi cho AS608 quét lại, vì lúc ghi CPU bị dừng */
    xFlashStoreSetLocked(pdFALSE);
    xCtrl.ucPinFail   = 0U;
    xCtrl.ucAdminFail = 0U;
    vCtrlBackToScan();
}

/**
  * @brief  Gửi 1 log cho task Comm. Hàng đợi đầy hoặc đang OTA thì bỏ log.
  * @param  usUser: ID người dùng, LOG_USER_NONE nếu không xác định
  * @param  ucMethod: cách xác thực LOG_M_xxx
  * @param  ucResult: kết quả LOG_RES_xxx
  * @param  ucDoor: trạng thái cửa LOG_DOOR_xxx
  * @param  ucReason: lý do LOG_R_xxx.
  * @retval None
  */
void vCtrlLog(uint16_t usUser, uint8_t ucMethod, uint8_t ucResult, uint8_t ucDoor, uint8_t ucReason)
{
    (void)xTaskCommLog(usUser, ucMethod, ucResult, ucDoor, ucReason);
}

/**
  * @brief  Tính thời gian khóa còn lại, làm tròn lên.
  * @param  None
  * @retval Số giây còn lại, 0 nếu đã hết.
  */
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

/**
  * @brief  Đọc bảng PIN từ flash vào RAM.
  * @note   Nếu flash trống hoặc hỏng thì toàn bộ PIN để trống, vẫn mở được bằng vân tay.
  * @param  None
  * @retval None
  */
static void prvLoadPins(void)
{
    (void)xFlashStoreLoadPins(xCtrl.cPins);
}

/**
  * @brief  Tìm người có PIN trùng với PIN đã nhập.
  * @note   Luôn duyệt hết bảng để thời gian không lộ vị trí của PIN đúng.
  * @param  pcPin: PIN đã nhập, 4 ký tự
  * @param  pusId: ID tìm được, chỉ hợp lệ khi trả về pdTRUE.
  * @retval pdTRUE nếu tìm thấy, pdFALSE nếu không.
  */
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

/**
  * @brief  Xử lý 1 sự kiện của task AS608.
  * @param  pxEvent: sự kiện nhận được.
  * @retval None
  */
static void prvHandleEvent(const AS608_Event *pxEvent)
{
    if (xCtrl.eState == CTRL_STATE_OTA) {
        return;
    }
    /* Trả lời muộn của lệnh xóa từ xa đã quá hạn */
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
            /* Lỗi của chính lệnh xóa: báo thất bại. Mất giao tiếp: chưa biết đã xóa hay chưa */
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

    case AS608_EVT_MATCH: /* Đúng vân tay: xóa số lần sai và mở cửa */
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

    case AS608_EVT_NO_MATCH: /* Sai vân tay: đủ 3 lần thì chuyển sang nhập PIN */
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

    case AS608_EVT_BAD_IMAGE: /* Ảnh xấu: không tính là 1 lần sai */
        vCtrlLine(2, "ANH XAU");
        vCtrlLine(3, "DAT LAI NGON TAY");
        vCtrlLine(4, "");
        vCtrlShowTemp();
        break;

    case AS608_EVT_DELETED:
        /* Kết quả của lệnh xóa từ xa: xóa tiếp PIN nếu là xóa người */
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
            /* Xóa từ xa thành công: ghi log ở trên, báo màn hình và đọc lại số mẫu */
            xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
            vCtrlLineNumber(2, "XOA TU XA ID ", xCtrl.usRemoteId, "");
            vCtrlLine(3, (xCtrl.ucRemoteCmd == COMM_CMD_DELETE_USER) ? "VAN TAY + PIN" : "CHI VAN TAY");
            vCtrlLine(4, "");
            vCtrlShowTemp();
            xTaskAS608SendCommand(AS608_CMD_READ_INDEX, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
            prvRemoteEnd(COMM_CMD_DONE);
            /* Đã trả kết quả cho Edge */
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

/**
  * @brief  Dừng quét vân tay và chuyển sang nhập PIN.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Về trạng thái quét vân tay.
  * @note   Giữ nguyên ucPinFail, để chờ hết giờ không được thêm lượt nhập PIN.
  * @param  None
  * @retval None
  */
void vCtrlBackToScan(void)
{
    xTaskAS608SendCommand(AS608_CMD_RESUME, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.eState         = CTRL_STATE_SCAN;
    xCtrl.ucFingerFail   = 0U;
    xCtrl.ucPinLen       = 0U;
    xCtrl.xRedrawPending = pdFALSE;
    vCtrlShowState();
}

/**
  * @brief  Kiểm tra và xử lý các mốc thời gian đã đến hạn.
  * @note   Khi thêm mốc mới phải thêm cả vào prvTicksToNextTimer().
  * @param  None
  * @retval None
  */
static void prvCheckTimers(void)
{
    TickType_t xNow = xTaskGetTickCount();
    uint16_t   usLeft;

    /* Servo tự đóng cửa, ở đây chỉ cập nhật trạng thái */
    if (xCtrl.ucDoorOpen != 0U && (int32_t)(xCtrl.xDoorUntil - xNow) <= 0) {
        xCtrl.ucDoorOpen = 0U;
    }

    /* AS608 không trả lời lệnh xóa từ xa */
    if (xCtrl.ucRemoteCmd != 0U &&
        (TickType_t)(xNow - xCtrl.xRemoteSince) >= (CTRL_REMOTE_MS / portTICK_RATE_MS)) {
        prvRemoteGiveUp();
    }

    /* Hết thời gian khóa thì mở, chưa hết thì cập nhật số giây */
    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        usLeft = usCtrlLockSecondsLeft();
        if (usLeft == 0U) {
            prvUnlock(LOG_R_LOCK_TIMEOUT);
        } else if (usLeft != xCtrl.usLockShownSec) {
            vCtrlShowCountdown(usLeft);
        }
        return;
    }

    /* Nhập PIN quá lâu không bấm phím */
    if (xCtrl.eState == CTRL_STATE_PIN &&
        (TickType_t)(xNow - xCtrl.xStateSince) >= (CTRL_PIN_IDLE_MS / portTICK_RATE_MS)) {
        vCtrlBackToScan();
        return;
    }

    /* Đến lúc quét vân tay trở lại sau khi mở bằng PIN */
    if (xCtrl.eState == CTRL_STATE_WAIT_RESUME &&
        (TickType_t)(xNow - xCtrl.xStateSince) >= (CTRL_RESUME_MS / portTICK_RATE_MS)) {
        vCtrlBackToScan();
        return;
    }
    if (xCtrl.eState == CTRL_STATE_WAIT_RESUME && xCtrl.xRedrawPending == pdFALSE) {
        vCtrlShowResumeLeft();
    }

    /* Ở menu quá lâu không bấm phím (trừ lúc chờ AS608, vì AS608 có hạn riêng) */
    if (xCtrlIsMenuState() == pdTRUE && xCtrl.eState != CTRL_STATE_MENU_BUSY &&
        (TickType_t)(xNow - xCtrl.xStateSince) >= (CTRL_MENU_IDLE_MS / portTICK_RATE_MS)) {
        /* Người mới chưa đặt PIN: xóa vân tay vừa đăng ký */
        if (xCtrl.eState == CTRL_STATE_MENU_PIN && xCtrl.eMenuItem == CTRL_ITEM_ADD) {
            xTaskAS608SendCommand(AS608_CMD_DELETE_ID, xCtrl.usMenuId, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
        }
        vCtrlExitMenu();
        return;
    }

    /* Hết thời gian hiện thông báo tạm */
    if (xCtrl.xRedrawPending == pdTRUE &&
        (TickType_t)(xNow - xCtrl.xRedrawSince) >= (CTRL_MSG_MS / portTICK_RATE_MS)) {
        xCtrl.xRedrawPending = pdFALSE;
        vCtrlShowState();
    }
}

/**
  * @brief  Tính thời gian đến mốc gần nhất, dùng làm thời gian chờ sự kiện.
  * @param  None
  * @retval Số tick cần chờ, tối đa CTRL_WDT_WAKE_MS.
  */
static TickType_t prvTicksToNextTimer(void)
{
    TickType_t xNow    = xTaskGetTickCount();
    TickType_t xWait   = pdMS_TO_TICKS(CTRL_WDT_WAKE_MS);
    TickType_t xSecond = (TickType_t)(1000U / portTICK_RATE_MS);
    TickType_t xLeft;

    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        xLeft = xCtrlTicksLeft(xCtrl.xLockSince, CTRL_LOCK_MS, xNow);
        /* Thức dậy đúng lúc số giây hiển thị thay đổi */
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

/**
  * @brief  Tính số tick còn lại của 1 khoảng thời gian.
  * @param  xSince: lúc bắt đầu
  * @param  ulMs: độ dài khoảng thời gian, đơn vị ms
  * @param  xNow: thời điểm hiện tại.
  * @retval Số tick còn lại, 0 nếu đã hết.
  */
TickType_t xCtrlTicksLeft(TickType_t xSince, uint32_t ulMs, TickType_t xNow)
{
    TickType_t xElapsed = (TickType_t)(xNow - xSince);
    TickType_t xTotal   = (TickType_t)(ulMs / portTICK_RATE_MS);

    return (xElapsed >= xTotal) ? 0U : (TickType_t)(xTotal - xElapsed);
}

/**
  * @brief  Xử lý 1 sự kiện của task Comm.
  * @param  pxComm: sự kiện nhận được.
  * @retval None
  */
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
        /* Chỉ đồng ý cập nhật khi đang rảnh ở màn quét vân tay */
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

/**
  * @brief  Thực hiện lệnh từ xa. Tag, boot ID và số thứ tự đã được task Comm kiểm tra.
  * @param  pxCmd: sự kiện COMM_EVT_COMMAND.
  * @retval None
  */
static void prvRemote(const Comm_Event *pxCmd)
{
    uint8_t ucStatus;

    /* Lệnh xóa trước đã quá hạn: kết thúc nó trước */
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
        /* Lệnh xóa: dừng quét rồi xóa, trả kết quả khi AS608 làm xong */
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

/**
  * @brief  Trả kết quả lệnh xóa từ xa và quét vân tay trở lại.
  * @param  ucStatus: kết quả COMM_CMD_DONE hoặc COMM_CMD_FAILED.
  * @retval None
  */
static void prvRemoteEnd(uint8_t ucStatus)
{
    (void)xTaskCommCommandResult(xCtrl.ulRemoteCounter, ucStatus);
    xCtrl.ucRemoteCmd = 0U;
    if (xCtrl.eState == CTRL_STATE_SCAN) {
        xTaskAS608SendCommand(AS608_CMD_RESUME, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    }
}

/**
  * @brief  Báo thất bại vì quá hạn, nhưng vẫn nhớ lệnh để xử lý trả lời muộn.
  * @param  None
  * @retval None
  */
static void prvRemoteGiveUp(void)
{
    xCtrl.ucRemoteLate = xCtrl.ucRemoteCmd;
    prvRemoteEnd(COMM_CMD_FAILED);
}

/**
  * @brief  Xử lý trả lời muộn của lệnh xóa từ xa đã báo thất bại.
  * @note   Nếu AS608 thật sự đã xóa thì vẫn xóa PIN, ghi log và gửi lại kết quả đúng.
  * @param  pxEvent: sự kiện của AS608.
  * @retval pdTRUE nếu sự kiện đã được xử lý ở đây, pdFALSE nếu cần xử lý tiếp.
  */
static BaseType_t prvRemoteLate(const AS608_Event *pxEvent)
{
    /* AS608 đã sang lệnh sau: lệnh xóa chắc chắn không còn trả lời nữa */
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

/**
  * @brief  Mở cửa và ghi nhớ thời điểm servo tự đóng.
  * @param  None
  * @retval None
  */
static void prvOpenDoor(void)
{
    xTaskServoSendCommand(SERVO_CMD_OPEN, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.ucDoorOpen = 1U;
    xCtrl.xDoorUntil = xTaskGetTickCount() + (TickType_t)(SERVO_HOLD_MS_DEFAULT / portTICK_RATE_MS);
}

/**
  * @brief  Đóng cửa ngay.
  * @param  None
  * @retval None
  */
static void prvCloseDoor(void)
{
    xTaskServoSendCommand(SERVO_CMD_CLOSE, 0, pdMS_TO_TICKS(CTRL_CMD_WAIT_MS));
    xCtrl.ucDoorOpen = 0U;
    xCtrl.xDoorUntil = xTaskGetTickCount();
}

/**
  * @brief  Xóa PIN của 1 ID và lưu lại flash.
  * @param  usId: ID cần xóa PIN.
  * @retval pdPASS nếu đã xóa hoặc vốn không có PIN, pdFAIL nếu lỗi flash.
  */
BaseType_t xCtrlClearPin(uint16_t usId)
{
    char    cOld[CTRL_PIN_LEN];
    uint8_t i;

    if (usId < FLASH_STORE_MAX_PIN && xCtrl.cPins[usId][0] != FLASH_STORE_PIN_EMPTY) {
        for (i = 0U; i < CTRL_PIN_LEN; i++) {
            cOld[i] = xCtrl.cPins[usId][i];
            xCtrl.cPins[usId][i] = FLASH_STORE_PIN_EMPTY;
        }
        /* Lỗi flash: trả lại PIN cũ để RAM và flash giống nhau */
        if (xFlashStoreSavePins(xCtrl.cPins) != pdPASS) {
            for (i = 0U; i < CTRL_PIN_LEN; i++) {
                xCtrl.cPins[usId][i] = cOld[i];
            }
            return pdFAIL;
        }
    }
    return pdPASS;
}

/**
  * @brief  Cập nhật trạng thái cửa cho task Comm. Task Comm tự gửi khi có thay đổi.
  * @param  None
  * @retval None
  */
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
