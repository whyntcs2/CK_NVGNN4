#include "ctrl_internal.h"

uint8_t ucCtrlAppendText(char *pcBuf, uint8_t ucLen, const char *pcText)
{
    while (*pcText != '\0' && ucLen < OLED_LINE_LEN) {
        pcBuf[ucLen++] = *pcText++;
    }
    return ucLen;
}

uint8_t ucCtrlAppendNumber(char *pcBuf, uint8_t ucLen, uint16_t usNumber)
{
    char    cDigits[6];
    uint8_t ucDigits = 0U;

    do {
        cDigits[ucDigits++] = (char)('0' + (usNumber % 10U));
        usNumber = (uint16_t)(usNumber / 10U);
    } while (usNumber != 0U);
    while (ucDigits > 0U && ucLen < OLED_LINE_LEN) {
        pcBuf[ucLen++] = cDigits[--ucDigits];
    }
    return ucLen;
}

void vCtrlLine(uint8_t ucLine, const char *pcText)
{
    xTaskOledPrint(ucLine, 0, pcText, CTRL_OLED_WAIT_MS / portTICK_RATE_MS);
}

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

void vCtrlShowWho(uint8_t ucLine, uint16_t usId)
{
    char cName[COMM_NAME_MAX + 1];

    if (xTaskCommCopyName(usId, cName, sizeof(cName)) == pdTRUE && cName[0] != '\0') {
        vCtrlLine(ucLine, cName);
    } else {
        vCtrlLineNumber(ucLine, "ID ", usId, "");
    }
}

void vCtrlShowTemp(void)
{
    xCtrl.xRedrawSince   = xTaskGetTickCount();
    xCtrl.xRedrawPending = pdTRUE;
}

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

void vCtrlShowResumeLeft(void)
{
    TickType_t xSecond = (TickType_t)(1000U / portTICK_RATE_MS);
    uint16_t   usLeft  = (uint16_t)((xCtrlTicksLeft(xCtrl.xStateSince, CTRL_RESUME_MS, xTaskGetTickCount()) +
                                     xSecond - 1U) / xSecond);

    if (usLeft != xCtrl.usLockShownSec) {
        xCtrl.usLockShownSec = usLeft;
        vCtrlLineNumber(4, "VAN TAY BAT LAI: ", usLeft, "S");
    }
}

void vCtrlShowLock(void)
{
    vCtrlLine(2, "HE THONG TAM KHOA");
    vCtrlShowCountdown(usCtrlLockSecondsLeft());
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
        vCtrlLine(6, (xCtrl.xWaitIndex == pdTRUE || xCtrl.eMenuItem == CTRL_ITEM_DELETE ||
                    xCtrl.eMenuItem == CTRL_ITEM_UNDO_ADD) ? "" : "B: HUY");
        break;

    default:
        break;
    }
}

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
        if (xCtrlListIdAt((uint16_t)(xCtrl.usListTop + ucRow), &usId) != pdTRUE) {
            vCtrlLine((uint8_t)(3U + ucRow), "");
            continue;
        }
        ucLen = ucCtrlAppendText(cBuf, 0, ((uint16_t)(xCtrl.usListTop + ucRow) == xCtrl.usListPos) ? "> ID " : "  ID ");
        ucLen = ucCtrlAppendNumber(cBuf, ucLen, usId);
        while (ucLen < 10U) {
            cBuf[ucLen++] = ' ';
        }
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
        xCtrl.usLockShownSec = 0xFFFFU;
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
