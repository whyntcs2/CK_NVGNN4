/**
  ******************************************************************************
  * @file    ctrl_ui.c
  * @brief   Phần hiển thị của task điều khiển: ghép chuỗi và vẽ từng màn hình.
  *          Dòng 0-1: tiêu đề cố định, dòng 2-6: nội dung, dòng 7: trạng thái kết nối.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "ctrl_internal.h"

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Nối chuỗi vào bộ đệm của 1 dòng, tối đa OLED_LINE_LEN ký tự.
  * @param  pcBuf: bộ đệm của dòng
  * @param  ucLen: độ dài hiện tại
  * @param  pcText: chuỗi cần nối.
  * @retval Độ dài mới (chưa thêm '\0').
  */
uint8_t ucCtrlAppendText(char *pcBuf, uint8_t ucLen, const char *pcText)
{
    while (*pcText != '\0' && ucLen < OLED_LINE_LEN) {
        pcBuf[ucLen++] = *pcText++;
    }
    return ucLen;
}

/**
  * @brief  Nối 1 số nguyên dương vào bộ đệm của 1 dòng.
  * @param  pcBuf: bộ đệm của dòng
  * @param  ucLen: độ dài hiện tại
  * @param  usNumber: số cần nối.
  * @retval Độ dài mới (chưa thêm '\0').
  */
uint8_t ucCtrlAppendNumber(char *pcBuf, uint8_t ucLen, uint16_t usNumber)
{
    char    cDigits[6];
    uint8_t ucDigits = 0U;

    /* Tách chữ số từ hàng đơn vị, sau đó ghi theo thứ tự ngược lại */
    do {
        cDigits[ucDigits++] = (char)('0' + (usNumber % 10U));
        usNumber = (uint16_t)(usNumber / 10U);
    } while (usNumber != 0U);
    while (ucDigits > 0U && ucLen < OLED_LINE_LEN) {
        pcBuf[ucLen++] = cDigits[--ucDigits];
    }
    return ucLen;
}

/**
  * @brief  Gửi 1 dòng chữ cho task OLED.
  * @param  ucLine: dòng từ 0 đến 7
  * @param  pcText: nội dung, chuỗi rỗng để xóa dòng.
  * @retval None
  */
void vCtrlLine(uint8_t ucLine, const char *pcText)
{
    xTaskOledPrint(ucLine, 0, pcText, CTRL_OLED_WAIT_MS / portTICK_RATE_MS);
}

/**
  * @brief  Hiện 1 dòng dạng <chuỗi đầu><số><chuỗi cuối>.
  * @param  ucLine: dòng từ 0 đến 7
  * @param  pcPrefix: chuỗi đứng trước số
  * @param  usNumber: số cần hiện
  * @param  pcSuffix: chuỗi đứng sau số.
  * @retval None
  */
void vCtrlLineNumber(uint8_t ucLine, const char *pcPrefix, uint16_t usNumber, const char *pcSuffix)
{
    char    cBuf[OLED_LINE_LEN + 1];
    uint8_t ucLen = 0U;

    ucLen = ucCtrlAppendText(cBuf, ucLen, pcPrefix);
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, usNumber);
    ucLen = ucCtrlAppendText(cBuf, ucLen, pcSuffix);
    cBuf[ucLen] = '\0';
    vCtrlLine(ucLine, cBuf);
}

/**
  * @brief  Hiện PIN đang gõ dạng "**--", không lộ phím đã bấm.
  * @param  ucLine: dòng từ 0 đến 7
  * @param  pcPrefix: chuỗi đứng trước PIN
  * @param  ucLen: số phím đã gõ.
  * @retval None
  */
void vCtrlShowMask(uint8_t ucLine, const char *pcPrefix, uint8_t ucLen)
{
    char    cBuf[OLED_LINE_LEN + 1];
    uint8_t ucPos = 0U;
    uint8_t i;

    while (*pcPrefix != '\0' && ucPos < OLED_LINE_LEN - CTRL_PIN_LEN) {
        cBuf[ucPos++] = *pcPrefix++;
    }
    for (i = 0U; i < CTRL_PIN_LEN; i++) {
        cBuf[ucPos++] = (i < ucLen) ? '*' : '-';
    }
    cBuf[ucPos] = '\0';
    vCtrlLine(ucLine, cBuf);
}

/**
  * @brief  Vẽ dòng 7: kết nối ESP32 / WiFi và tình trạng cảm biến.
  * @param  None
  * @retval None
  */
void vCtrlShowStatus(void)
{
    char    cBuf[OLED_LINE_LEN + 1];
    uint8_t ucLen;

    if (xCtrl.ucLink == 0U) {
        ucLen = ucCtrlAppendText(cBuf, 0, "ESP32 -- ");
    } else if (xCtrl.ucWifi == 0U) {
        ucLen = ucCtrlAppendText(cBuf, 0, "WIFI --  ");
    } else {
        ucLen = ucCtrlAppendText(cBuf, 0, "WIFI OK  ");
    }
    if (xCtrl.ucSensorOk == 0U) {
        ucLen = ucCtrlAppendText(cBuf, ucLen, "CB LOI");
    } else if (xCtrl.ucSensorOk == 2U) {
        ucLen = ucCtrlAppendText(cBuf, ucLen, "CB ..");
    } else {
        ucLen = ucCtrlAppendText(cBuf, ucLen, "CB: ");
        ucLen = ucCtrlAppendNumber(cBuf, ucLen, xCtrl.usSensorCount);
        ucLen = ucCtrlAppendText(cBuf, ucLen, " MAU");
    }
    cBuf[ucLen] = '\0';
    vCtrlLine(7, cBuf);
}

/**
  * @brief  Hiện tên người dùng, chưa có tên thì hiện "ID n".
  * @param  ucLine: dòng từ 0 đến 7
  * @param  usId: ID người dùng.
  * @retval None
  */
void vCtrlShowWho(uint8_t ucLine, uint16_t usId)
{
    char cName[COMM_NAME_MAX + 1];

    if (xTaskCommCopyName(usId, cName, sizeof(cName)) == pdTRUE && cName[0] != '\0') {
        vCtrlLine(ucLine, cName);
    } else {
        vCtrlLineNumber(ucLine, "ID ", usId, "");
    }
}

/**
  * @brief  Đánh dấu nội dung vừa vẽ là thông báo tạm.
  * @note   Sau CTRL_MSG_MS, prvCheckTimers() sẽ vẽ lại màn hình chính.
  * @param  None
  * @retval None
  */
void vCtrlShowTemp(void)
{
    xCtrl.xRedrawSince   = xTaskGetTickCount();
    xCtrl.xRedrawPending = pdTRUE;
}

/**
  * @brief  Hiện thời gian khóa còn lại dạng "CON m:ss".
  * @param  usSeconds: số giây còn lại.
  * @retval None
  */
void vCtrlShowCountdown(uint16_t usSeconds)
{
    char cBuf[12];

    xCtrl.usLockShownSec = usSeconds;
    cBuf[0] = 'C'; cBuf[1] = 'O'; cBuf[2] = 'N'; cBuf[3] = ' ';
    cBuf[4] = (char)('0' + (usSeconds / 60U) % 10U);
    cBuf[5] = ':';
    cBuf[6] = (char)('0' + (usSeconds % 60U) / 10U);
    cBuf[7] = (char)('0' + (usSeconds % 10U));
    cBuf[8] = '\0';
    vCtrlLine(3, cBuf);
}

/**
  * @brief  Hiện số giây còn lại đến khi quét vân tay trở lại.
  * @param  None
  * @retval None
  */
void vCtrlShowResumeLeft(void)
{
    TickType_t xSecond = (TickType_t)(1000U / portTICK_RATE_MS);
    uint16_t   usLeft  = (uint16_t)((xCtrlTicksLeft(xCtrl.xStateSince, CTRL_RESUME_MS, xTaskGetTickCount()) +
                                     xSecond - 1U) / xSecond);

    /* Chỉ vẽ khi số giây thay đổi để không làm đầy hàng đợi OLED */
    if (usLeft != xCtrl.usLockShownSec) {
        xCtrl.usLockShownSec = usLeft;
        vCtrlLineNumber(4, "VAN TAY BAT LAI: ", usLeft, "S");
    }
}

/**
  * @brief  Vẽ màn hình khóa tạm.
  * @param  None
  * @retval None
  */
void vCtrlShowLock(void)
{
    vCtrlLine(2, "HE THONG TAM KHOA");
    vCtrlShowCountdown(usCtrlLockSecondsLeft());
    /* Hết lượt nhập PIN admin: chỉ còn cách chờ hết thời gian khóa */
    if (xCtrl.ucAdminFail >= CTRL_MAX_ADMIN_FAIL) {
        vCtrlLine(4, "DA KHOA BAN PHIM");
        vCtrlLine(5, "CHO HET THOI GIAN");
        vCtrlLine(6, "");
        return;
    }
    vCtrlShowMask(4, "PIN ADMIN: ", xCtrl.ucPinLen);
    if (xCtrl.ucAdminFail > 0U) {
        vCtrlLineNumber(5, "SAI ADMIN ", xCtrl.ucAdminFail, "/3");
    } else {
        vCtrlLine(5, "");
    }
    vCtrlLine(6, "C: XOA");
}

/**
  * @brief  Vẽ màn hình nhập PIN mở cửa.
  * @param  None
  * @retval None
  */
void vCtrlShowPinEntry(void)
{
    vCtrlLine(2, "NHAP PIN 4 SO");
    vCtrlShowMask(3, "PIN: ", xCtrl.ucPinLen);
    if (xCtrl.ucPinFail > 0U) {
        vCtrlLineNumber(4, "SAI PIN ", xCtrl.ucPinFail, "/3");
    } else {
        vCtrlLine(4, "");
    }
    vCtrlLine(5, "");
    vCtrlLine(6, "C:XOA B:THOAT D:MENU");
}

/**
  * @brief  Vẽ màn hình ứng với trạng thái menu hiện tại.
  * @param  None
  * @retval None
  */
void vCtrlShowMenu(void)
{
    switch (xCtrl.eState) {
    case CTRL_STATE_MENU_AUTH:
        vCtrlLine(2, "MENU QUAN LY");
        vCtrlShowMask(3, "PIN ADMIN: ", xCtrl.ucPinLen);
        if (xCtrl.ucPinFail > 0U) {
            vCtrlLineNumber(4, "SAI PIN ", xCtrl.ucPinFail, "/3");
        } else {
            vCtrlLine(4, "");
        }
        vCtrlLine(5, "");
        vCtrlLine(6, "C: XOA  D: THOAT");
        break;

    case CTRL_STATE_MENU_MAIN:
        vCtrlLine(2, "MENU QUAN LY");
        vCtrlLine(3, "1 THEM    2 XOA");
        vCtrlLine(4, "3 LAM LAI VAN TAY");
        vCtrlLine(5, "4 TRA     5 DOI PIN");
        vCtrlLine(6, "B: THOAT");
        break;

    case CTRL_STATE_MENU_LIST:
        vCtrlShowList();
        break;

    case CTRL_STATE_MENU_CONFIRM:
        vCtrlLine(2, "XOA NGUOI");
        vCtrlLineNumber(3, "XOA ID ", xCtrl.usMenuId, " ?");
        vCtrlLine(4, "XOA VAN TAY VA PIN");
        vCtrlLine(5, "");
        vCtrlLine(6, "#: DONG Y  B: HUY");
        break;

    case CTRL_STATE_MENU_PIN:
        vCtrlLineNumber(2, (xCtrl.eMenuItem == CTRL_ITEM_ADD) ? "DAT PIN ID " : "DOI PIN ID ", xCtrl.usMenuId, "");
        vCtrlShowMask(3, "PIN MOI: ", xCtrl.ucPinLen);
        vCtrlLine(4, "");
        vCtrlLine(5, "");
        vCtrlLine(6, "C: XOA  B: HUY");
        break;

    case CTRL_STATE_MENU_BUSY:
        if (xCtrl.xWaitIndex == pdTRUE) {
            vCtrlLine(2, "DANG DOC DANH SACH");
            vCtrlLine(3, "");
        } else if (xCtrl.eMenuItem == CTRL_ITEM_ADD) {
            vCtrlLine(2, "THEM NGUOI MOI");
            vCtrlLine(3, "CHO CAM BIEN...");
        } else if (xCtrl.eMenuItem == CTRL_ITEM_REENROLL) {
            vCtrlLineNumber(2, "LAM LAI ID ", xCtrl.usMenuId, "");
            vCtrlLine(3, "CHO CAM BIEN...");
        } else if (xCtrl.eMenuItem == CTRL_ITEM_LOOKUP) {
            vCtrlLine(2, "TRA VAN TAY");
            vCtrlLine(3, "DAT NGON TAY");
        } else if (xCtrl.eMenuItem == CTRL_ITEM_UNDO_ADD) {
            vCtrlLine(2, "HUY THEM NGUOI");
            vCtrlLine(3, "DANG XOA VAN TAY...");
        } else {
            vCtrlLineNumber(2, "DANG XOA ID ", xCtrl.usMenuId, "");
            vCtrlLine(3, "");
        }
        vCtrlLine(4, "");
        vCtrlLine(5, "");
        /* Việc xóa và đọc danh sách không hủy được */
        vCtrlLine(6, (xCtrl.xWaitIndex == pdTRUE || xCtrl.eMenuItem == CTRL_ITEM_DELETE ||
                    xCtrl.eMenuItem == CTRL_ITEM_UNDO_ADD) ? "" : "B: HUY");
        break;

    default:
        break;
    }
}

/**
  * @brief  Vẽ danh sách ID: tiêu đề, 3 ID và hướng dẫn phím.
  * @param  None
  * @retval None
  */
void vCtrlShowList(void)
{
    char     cBuf[OLED_LINE_LEN + 1];
    uint8_t  ucLen;
    uint8_t  ucRow;
    uint16_t usId;

    if (xCtrl.eMenuItem == CTRL_ITEM_DELETE) {
        ucLen = ucCtrlAppendText(cBuf, 0, "CHON XOA ");
    } else if (xCtrl.eMenuItem == CTRL_ITEM_REENROLL) {
        ucLen = ucCtrlAppendText(cBuf, 0, "CHON LAM LAI ");
    } else {
        ucLen = ucCtrlAppendText(cBuf, 0, "CHON DOI PIN ");
    }
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, (uint16_t)(xCtrl.usListPos + 1U));
    ucLen = ucCtrlAppendText(cBuf, ucLen, "/");
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, xCtrl.usListCount);
    cBuf[ucLen] = '\0';
    vCtrlLine(2, cBuf);

    for (ucRow = 0U; ucRow < CTRL_LIST_ROWS; ucRow++) {
        /* Hết danh sách: xóa dòng thừa */
        if (xCtrlListIdAt((uint16_t)(xCtrl.usListTop + ucRow), &usId) != pdTRUE) {
            vCtrlLine((uint8_t)(3U + ucRow), "");
            continue;
        }
        ucLen = ucCtrlAppendText(cBuf, 0, ((uint16_t)(xCtrl.usListTop + ucRow) == xCtrl.usListPos) ? "> ID " : "  ID ");
        ucLen = ucCtrlAppendNumber(cBuf, ucLen, usId);
        /* Canh cột trạng thái PIN */
        while (ucLen < 10U) {
            cBuf[ucLen++] = ' ';
        }
        /* ID từ 32 trở lên không có chỗ lưu PIN */
        if (usId >= FLASH_STORE_MAX_PIN) {
            ucLen = ucCtrlAppendText(cBuf, ucLen, "-");
        } else if (xCtrl.cPins[usId][0] != FLASH_STORE_PIN_EMPTY) {
            ucLen = ucCtrlAppendText(cBuf, ucLen, "CO PIN");
        } else {
            ucLen = ucCtrlAppendText(cBuf, ucLen, "CHUA PIN");
        }
        cBuf[ucLen] = '\0';
        vCtrlLine((uint8_t)(3U + ucRow), cBuf);
    }
    vCtrlLine(6, "A/B:CUON #:OK C:LAI");
}

/**
  * @brief  Vẽ màn hình chính của trạng thái hiện tại.
  * @param  None
  * @retval None
  */
void vCtrlShowState(void)
{
    if (xCtrl.eState == CTRL_STATE_OTA) {
        vCtrlLine(2, "DANG CAP NHAT FW");
        vCtrlLine(3, "KHONG TAT NGUON");
        vCtrlLine(4, "");
        vCtrlLine(5, "");
        vCtrlLine(6, "");
        return;
    }
    if (xCtrlIsMenuState() == pdTRUE) {
        vCtrlShowMenu();
        return;
    }
    if (xCtrl.eState == CTRL_STATE_LOCKED) {
        xCtrl.usLockShownSec = 0xFFFFU; /* Buộc vẽ lại số giây */
        vCtrlShowLock();
        return;
    }
    if (xCtrl.eState == CTRL_STATE_PIN) {
        vCtrlShowPinEntry();
        return;
    }
    if (xCtrl.eState == CTRL_STATE_WAIT_RESUME) {
        vCtrlLine(2, "CUA DA MO BANG PIN");
        vCtrlLine(3, "");
        xCtrl.usLockShownSec = 0xFFFFU;
        vCtrlShowResumeLeft();
        vCtrlLine(5, "");
        vCtrlLine(6, "");
        return;
    }
    vCtrlLine(2, "MOI DAT NGON TAY");
    vCtrlLine(3, "");
    vCtrlLine(4, "");
    vCtrlLine(5, "");
    vCtrlLine(6, "*: NHAP PIN  D: MENU");
}

/**
  * @brief  Hiện heap và stack còn trống (phím 0 ở menu chính).
  * @note   Heap tính bằng byte, stack tính bằng word (4 byte).
  * @param  None
  * @retval None
  */
void vCtrlShowDiag(void)
{
    char         cBuf[OLED_LINE_LEN + 1];
    uint8_t      ucLen;
    TaskHandle_t xComm = xTaskGetHandle("COMM");
    TaskHandle_t xAs   = xTaskGetHandle("AS608");

    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    vCtrlMenuDone();

    ucLen = ucCtrlAppendText(cBuf, 0, "HEAP ");
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, (uint16_t)xPortGetFreeHeapSize());
    ucLen = ucCtrlAppendText(cBuf, ucLen, " MIN ");
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, (uint16_t)xPortGetMinimumEverFreeHeapSize());
    cBuf[ucLen] = '\0';
    vCtrlLine(2, cBuf);
    vCtrlLineNumber(3, "STACK CTRL ", (uint16_t)uxTaskGetStackHighWaterMark(NULL), "");
    if (xComm != NULL) {
        vCtrlLineNumber(4, "STACK COMM ", (uint16_t)uxTaskGetStackHighWaterMark(xComm), "");
    } else {
        vCtrlLine(4, "COMM KHONG CHAY");
    }
    if (xAs != NULL) {
        vCtrlLineNumber(5, "STACK AS608 ", (uint16_t)uxTaskGetStackHighWaterMark(xAs), "");
    }
}

#ifdef COMM_BENCH

/**
  * @brief  Hiện 1 dòng kết quả đo: tên, số byte và thời gian.
  * @param  ucLine: dòng từ 0 đến 7
  * @param  pcName: tên cách đóng gói
  * @param  usBytes: số byte
  * @param  usUs10: thời gian, đơn vị 0,1 us.
  * @retval None
  */
static void prvBenchLine(uint8_t ucLine, const char *pcName, uint16_t usBytes, uint16_t usUs10)
{
    char    cBuf[OLED_LINE_LEN + 1];
    uint8_t ucLen;

    ucLen = ucCtrlAppendText(cBuf, 0, pcName);
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, usBytes);
    ucLen = ucCtrlAppendText(cBuf, ucLen, "B ");
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, (uint16_t)(usUs10 / 10U));
    ucLen = ucCtrlAppendText(cBuf, ucLen, ".");
    ucLen = ucCtrlAppendNumber(cBuf, ucLen, (uint16_t)(usUs10 % 10U));
    ucLen = ucCtrlAppendText(cBuf, ucLen, "US");
    cBuf[ucLen] = '\0';
    vCtrlLine(ucLine, cBuf);
}

/**
  * @brief  Đo và hiện kết quả so sánh cách đóng gói (phím 9 ở menu chính).
  * @param  None
  * @retval None
  */
void vCtrlShowBench(void)
{
    CommBench xBench;

    CommBench_Run(&xBench);
    xTaskBuzzerPlay(BUZZER_SOUND_BEEP, 0);
    vCtrlMenuDone();

    vCtrlLine(2, "1 SU KIEN, MIN 20 LAN");
    prvBenchLine(3, "PB   ", xBench.usPbBytes, xBench.usPbUs10);
    prvBenchLine(4, "JSON ", xBench.usJsonBytes, xBench.usJsonUs10);
    prvBenchLine(5, "PB+AES ", xBench.usSealBytes, xBench.usSealUs10);
}
#endif
