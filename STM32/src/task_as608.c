#include "task_as608.h"
#include "as608.h"
#include "uart.h"                  
#include "task.h"
#include "queue.h"

#define AS608_TASK_STACK        256
#define AS608_CMD_QUEUE_LEN     4
#define AS608_EVT_QUEUE_LEN     8
#define AS608_BOOT_DELAY_MS     300
#define AS608_RETRY             3
#define AS608_RETRY_DELAY_MS    100
#define AS608_SCAN_PERIOD_MS    250
#define AS608_POLL_MS           100
#define AS608_REMOVE_TIMEOUT_MS 5000
#define AS608_ERROR_BACKOFF_MS  1000
#define AS608_ENROLL_TIMEOUT_MS 10000

typedef enum {
    AS608_STATE_SCAN = 0,
    AS608_STATE_PAUSED
} AS608_State;

typedef enum {
    AS608_WAIT_OK = 0,
    AS608_WAIT_TIMEOUT,
    AS608_WAIT_CANCEL,
    AS608_WAIT_COMM
} AS608_WaitResult;

static QueueHandle_t xCmdQueue   = NULL;
static QueueHandle_t xEventQueue = NULL;

static uint8_t       ucIndexMap[AS608_INDEX_BYTES];
static void          vTaskAS608(void *pvParameters);
static void          prvSendEvent(AS608_EventType eType, uint16_t usId, uint16_t usValue);
static void          prvStartup(void);
static IdxTbl_Status prvCountTemplates(uint16_t *pusCount);
static void          prvHandleCommand(const AS608_Command *pxCmd, AS608_State *peState);
static void          prvScanOnce(AS608_State *peState);
static void          prvWaitRemove(void);
static BaseType_t    prvCheckCancel(uint16_t usWaitMs);
static AS608_WaitResult prvCapture(uint8_t ucBuffer);
static AS608_WaitResult prvWaitRemoveCancel(void);
static void          prvEnrollEnd(AS608_WaitResult eWait);
static void          prvEnrollTo(uint16_t usTargetId, uint8_t ucIsReenroll);
static void          prvEnroll(void);
static void          prvReenroll(uint16_t usId);
static void          prvLookup(void);
static void          prvDeleteId(uint16_t usId);
static void          prvReadIndex(void);

BaseType_t xTaskAS608Create(UBaseType_t uxPriority)
{
    xCmdQueue   = xQueueCreate(AS608_CMD_QUEUE_LEN, sizeof(AS608_Command));
    xEventQueue = xQueueCreate(AS608_EVT_QUEUE_LEN, sizeof(AS608_Event));
    if (xCmdQueue == NULL || xEventQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskAS608, "AS608", AS608_TASK_STACK, NULL, uxPriority, NULL);
}

BaseType_t xTaskAS608SendCommand(AS608_CmdType eCmd, uint16_t usId, TickType_t xTicksToWait)
{
    AS608_Command xCmd;

    xCmd.eCmd = eCmd;
    xCmd.usId = usId;
    if (eCmd == AS608_CMD_CANCEL) {
        return xQueueSendToFront(xCmdQueue, &xCmd, xTicksToWait);
    }
    return xQueueSendToBack(xCmdQueue, &xCmd, xTicksToWait);
}

BaseType_t xTaskAS608GetEvent(AS608_Event *pxEvent, TickType_t xTicksToWait)
{
    return xQueueReceive(xEventQueue, pxEvent, xTicksToWait);
}

BaseType_t xTaskAS608HasId(uint16_t usId)
{
    if (usId >= AS608_MAX_ID) {
        return pdFALSE;
    }
    return ((ucIndexMap[usId / 8U] & (1U << (usId % 8U))) != 0U) ? pdTRUE : pdFALSE;
}

static void prvSendEvent(AS608_EventType eType, uint16_t usId, uint16_t usValue)
{
    AS608_Event xEvent;

    xEvent.eType   = eType;
    xEvent.usId    = usId;
    xEvent.usValue = usValue;
    xQueueSendToBack(xEventQueue, &xEvent, 0);
}

static IdxTbl_Status prvCountTemplates(uint16_t *pusCount)
{
    uint8_t       ucTable[32];
    uint8_t       ucPage;
    uint16_t      usTotal = 0;
    IdxTbl_Status eStatus;

    for (ucPage = 0; ucPage < AS608_IDX_PAGES; ucPage++) {
        eStatus = as608_ReadIndexTable(ucPage, ucTable);
        if (eStatus != IdxTbl_OK) {
            return eStatus;
        }
        usTotal = (uint16_t)(usTotal + idx_count(ucTable));
    }
    *pusCount = usTotal;
    return IdxTbl_OK;
}

static void prvStartup(void)
{
    IdxTbl_Status eIdx = IdxTbl_COMM_ERR;
    uint16_t      usCount = 0;
    uint8_t       ucTry;

    vTaskDelay(AS608_BOOT_DELAY_MS / portTICK_RATE_MS);
    as608_init(AS608_UART);

    for (ucTry = 0; ucTry < AS608_RETRY; ucTry++) {
        eIdx = prvCountTemplates(&usCount);
        if (eIdx == IdxTbl_OK) {
            break;
        }
        vTaskDelay(AS608_RETRY_DELAY_MS / portTICK_RATE_MS);
    }

    if (eIdx == IdxTbl_OK) {
        prvSendEvent(AS608_EVT_READY, usCount, 0);
    } else {
        prvSendEvent(AS608_EVT_ERROR, 0, (uint16_t)eIdx);
    }
}

static void prvHandleCommand(const AS608_Command *pxCmd, AS608_State *peState)
{
    switch (pxCmd->eCmd) {
    case AS608_CMD_PAUSE:
        *peState = AS608_STATE_PAUSED;
        prvSendEvent(AS608_EVT_PAUSED, 0, 0);
        break;
    case AS608_CMD_RESUME:
        *peState = AS608_STATE_SCAN;
        prvSendEvent(AS608_EVT_RESUMED, 0, 0);
        break;
    case AS608_CMD_ENROLL:
        prvEnroll();
        break;
    case AS608_CMD_CANCEL:
        break;
    case AS608_CMD_REENROLL:
        prvReenroll(pxCmd->usId);
        break;
    case AS608_CMD_DELETE_ID:
        prvDeleteId(pxCmd->usId);
        break;
    case AS608_CMD_LOOKUP:
        prvLookup();
        break;
    case AS608_CMD_READ_INDEX:
        prvReadIndex();
        break;
    default:
        break;
    }
}

static void prvWaitRemove(void)
{
    TickType_t    xStart = xTaskGetTickCount();
    GenImg_Status eImg;
    AS608_Command xCmd;

    while ((TickType_t)(xTaskGetTickCount() - xStart) < pdMS_TO_TICKS(AS608_REMOVE_TIMEOUT_MS)) {
        eImg = as608_GenImg();
        if (eImg == GenImg_NO_FINGER || eImg == GenImg_COMM_ERR || eImg == GenImg_PKT_ERR) {
            return;
        }
        if (xQueuePeek(xCmdQueue, &xCmd, AS608_POLL_MS / portTICK_RATE_MS) == pdPASS) {
            if (xCmd.eCmd == AS608_CMD_PAUSE) {
                return;
            }
            vTaskDelay(AS608_POLL_MS / portTICK_RATE_MS);
        }
    }
}

static void prvScanOnce(AS608_State *peState)
{
    static uint8_t  ucCommErr  = 0;
    static uint8_t  ucReported = 0;
    AS608_Command   xCmd;
    Identify_Status eId;
    uint16_t        usId = 0;
    uint16_t        usScore = 0;

    eId = as608_identify(&usId, &usScore);

    if (eId != ID_COMM_ERR) {
        if (ucReported != 0U) {
            uint16_t usCount = 0;
            if (prvCountTemplates(&usCount) == IdxTbl_OK) {
                prvSendEvent(AS608_EVT_READY, usCount, 0);
            }
        }
        ucCommErr  = 0;
        ucReported = 0;
    }

    switch (eId) {
    case ID_NO_FINGER:
        if (xQueueReceive(xCmdQueue, &xCmd, AS608_SCAN_PERIOD_MS / portTICK_RATE_MS) == pdPASS) {
            prvHandleCommand(&xCmd, peState);
        }
        break;

    case ID_OK:
        prvSendEvent(AS608_EVT_MATCH, usId, usScore);
        prvWaitRemove();
        break;

    case ID_NOT_FOUND:
        prvSendEvent(AS608_EVT_NO_MATCH, 0, 0);
        prvWaitRemove();
        break;

    case ID_BAD_IMAGE:
        prvSendEvent(AS608_EVT_BAD_IMAGE, 0, 0);
        prvWaitRemove();
        break;

    default:
    {
        TickType_t xBackoff;
        ucCommErr++;
        if (ucCommErr >= AS608_RETRY && ucReported == 0) {
            prvSendEvent(AS608_EVT_ERROR, 0, 0xFF);
            ucReported = 1;
        }
        xBackoff = pdMS_TO_TICKS((ucCommErr >= AS608_RETRY) ? AS608_ERROR_BACKOFF_MS : AS608_RETRY_DELAY_MS);
        if (xQueueReceive(xCmdQueue, &xCmd, xBackoff) == pdPASS) {
            prvHandleCommand(&xCmd, peState);
        }
        break;
    }
    }
}

static BaseType_t prvCheckCancel(uint16_t usWaitMs)
{
    AS608_Command xCmd;

    if (xQueuePeek(xCmdQueue, &xCmd, usWaitMs / portTICK_RATE_MS) == pdPASS) {
        if (xCmd.eCmd == AS608_CMD_CANCEL) {
            xQueueReceive(xCmdQueue, &xCmd, 0);
            return pdTRUE;
        }
        vTaskDelay(usWaitMs / portTICK_RATE_MS);
    }
    return pdFALSE;
}

static AS608_WaitResult prvCapture(uint8_t ucBuffer)
{
    TickType_t    xStart = xTaskGetTickCount();
    uint8_t       ucBadSent = 0;
    GenImg_Status eImg;
    Img2Tz_Status eTz;

    for (;;) {
        eImg = as608_GenImg();
        if (eImg == GenImg_OK) {
            eTz = as608_Img2Tz(ucBuffer);
            if (eTz == Img2Tz_OK) {
                return AS608_WAIT_OK;
            }
            if (eTz == Img2Tz_COMM_ERR || eTz == Img2Tz_PKT_ERR) {
                return AS608_WAIT_COMM;
            }
            eImg = GenImg_IMG_FAIL;
        }

        if (eImg == GenImg_IMG_FAIL) {
            if (ucBadSent == 0) {
                prvSendEvent(AS608_EVT_BAD_IMAGE, 0, 0);
                ucBadSent = 1;
            }
        } else if (eImg != GenImg_NO_FINGER) {
            return AS608_WAIT_COMM;
        }

        if ((TickType_t)(xTaskGetTickCount() - xStart) >= pdMS_TO_TICKS(AS608_ENROLL_TIMEOUT_MS)) {
            return AS608_WAIT_TIMEOUT;
        }
        if (prvCheckCancel(AS608_POLL_MS) == pdTRUE) {
            return AS608_WAIT_CANCEL;
        }
    }
}

static AS608_WaitResult prvWaitRemoveCancel(void)
{
    TickType_t    xStart = xTaskGetTickCount();
    GenImg_Status eImg;

    for (;;) {
        eImg = as608_GenImg();
        if (eImg == GenImg_NO_FINGER) {
            return AS608_WAIT_OK;
        }
        if (eImg == GenImg_COMM_ERR || eImg == GenImg_PKT_ERR) {
            return AS608_WAIT_COMM;
        }
        if ((TickType_t)(xTaskGetTickCount() - xStart) >= pdMS_TO_TICKS(AS608_ENROLL_TIMEOUT_MS)) {
            return AS608_WAIT_TIMEOUT;
        }
        if (prvCheckCancel(AS608_POLL_MS) == pdTRUE) {
            return AS608_WAIT_CANCEL;
        }
    }
}

static void prvEnrollEnd(AS608_WaitResult eWait)
{
    if (eWait == AS608_WAIT_CANCEL) {
        prvSendEvent(AS608_EVT_CANCELLED, 0, 0);
    } else if (eWait == AS608_WAIT_TIMEOUT) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_TIMEOUT);
    } else {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_COMM);
    }
    prvWaitRemove();
}

static void prvEnrollTo(uint16_t usTargetId, uint8_t ucIsReenroll)
{
    Search_Status    eSearch;
    Enroll_Status    eSave;
    AS608_WaitResult eWait;
    uint16_t         usDupId = 0;
    uint16_t         usScore = 0;

    prvSendEvent(AS608_EVT_ENROLL_STEP, usTargetId, AS608_STEP_PLACE_1);
    eWait = prvCapture(1);
    if (eWait != AS608_WAIT_OK) {
        prvEnrollEnd(eWait);
        return;
    }

    eSearch = as608_Search(1, 0, AS608_LIB_SIZE, &usDupId, &usScore);
    if (eSearch == Search_OK) {
        if (!(ucIsReenroll && usDupId == usTargetId)) {
            prvSendEvent(AS608_EVT_DUPLICATE, usDupId, usScore);
            prvWaitRemove();
            return;
        }
    } else if (eSearch != Search_NO_MATCH) {
        prvEnrollEnd(AS608_WAIT_COMM);
        return;
    }

    prvSendEvent(AS608_EVT_ENROLL_STEP, usTargetId, AS608_STEP_REMOVE);
    eWait = prvWaitRemoveCancel();
    if (eWait != AS608_WAIT_OK) {
        prvEnrollEnd(eWait);
        return;
    }

    prvSendEvent(AS608_EVT_ENROLL_STEP, usTargetId, AS608_STEP_PLACE_2);
    eWait = prvCapture(2);
    if (eWait != AS608_WAIT_OK) {
        prvEnrollEnd(eWait);
        return;
    }

    eSave = as608_enroll_save(usTargetId);
    if (eSave == ENROLL_OK) {
        prvSendEvent(AS608_EVT_ENROLL_OK, usTargetId, 0);
    } else if (eSave == ENROLL_MISMATCH) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_MISMATCH);
    } else if (eSave == ENROLL_ID_INVALID) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_INVALID_ID);
    } else if (eSave == ENROLL_FLASH_ERR) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_FLASH);
    } else {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_COMM);
    }

    prvWaitRemove();
}

static void prvEnroll(void)
{
    FreeId_Status eFree;
    uint16_t      usNewId = 0;

    eFree = as608_find_free_id(&usNewId);
    if (eFree == FREE_FULL) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_FULL);
        return;
    }
    if (eFree != FREE_OK) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, 0, AS608_FAIL_COMM);
        return;
    }
    prvEnrollTo(usNewId, 0);
}

static void prvReenroll(uint16_t usId)
{
    if (usId >= AS608_LIB_SIZE) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, usId, AS608_FAIL_INVALID_ID);
        return;
    }
    prvEnrollTo(usId, 1);
}

static void prvLookup(void)
{
    AS608_WaitResult eWait;
    Search_Status    eSearch;
    uint16_t         usId = 0;
    uint16_t         usScore = 0;

    eWait = prvCapture(1);
    if (eWait == AS608_WAIT_CANCEL) {
        prvSendEvent(AS608_EVT_CANCELLED, 0, 0);
        return;
    }
    if (eWait == AS608_WAIT_TIMEOUT) {
        prvSendEvent(AS608_EVT_TIMEOUT, 0, 0);
        return;
    }
    if (eWait != AS608_WAIT_OK) {
        prvSendEvent(AS608_EVT_ERROR, 0, 0xFF);
        return;
    }

    eSearch = as608_Search(1, 0, AS608_LIB_SIZE, &usId, &usScore);
    if (eSearch == Search_OK) {
        prvSendEvent(AS608_EVT_LOOKUP_RESULT, usId, usScore);
    } else if (eSearch == Search_NO_MATCH) {
        prvSendEvent(AS608_EVT_NOT_FOUND, 0, 0);
    } else {
        prvSendEvent(AS608_EVT_ERROR, 0, (uint16_t)eSearch);
    }
    prvWaitRemove();
}

static void prvDeleteId(uint16_t usId)
{
    Delete_Status eDel;

    if (usId >= AS608_LIB_SIZE) {
        prvSendEvent(AS608_EVT_ERROR, usId, (uint16_t)Delete_FAIL);
        return;
    }
    eDel = as608_DeletChar(usId, 1);
    if (eDel == Delete_OK) {
        prvSendEvent(AS608_EVT_DELETED, usId, 0);
    } else {
        prvSendEvent(AS608_EVT_ERROR, usId, (uint16_t)eDel);
    }
}

static void prvReadIndex(void)
{
    uint8_t       ucTable[32];
    uint8_t       ucMap[AS608_INDEX_BYTES];
    uint8_t       ucPage;
    uint8_t       ucTry;
    uint16_t      usPos;
    uint16_t      usId;
    uint16_t      usCount = 0;
    IdxTbl_Status eStatus = IdxTbl_COMM_ERR;

    for (usPos = 0; usPos < AS608_INDEX_BYTES; usPos++) {
        ucMap[usPos] = 0;
    }

    for (ucPage = 0; ucPage < AS608_IDX_PAGES; ucPage++) {
        for (ucTry = 0; ucTry < AS608_RETRY; ucTry++) {
            eStatus = as608_ReadIndexTable(ucPage, ucTable);
            if (eStatus == IdxTbl_OK) {
                break;
            }
            vTaskDelay(AS608_RETRY_DELAY_MS / portTICK_RATE_MS);
        }
        if (eStatus != IdxTbl_OK) {
            prvSendEvent(AS608_EVT_ERROR, 0, (uint16_t)eStatus);
            return;
        }
        for (usPos = 0; usPos < 256U; usPos++) {
            usId = (uint16_t)(ucPage * 256U + usPos);
            if (usId < AS608_MAX_ID && idx_is_used(ucTable, (uint8_t)usPos) != 0) {
                ucMap[usId / 8U] = (uint8_t)(ucMap[usId / 8U] | (1U << (usId % 8U)));
                usCount++;
            }
        }
    }

    taskENTER_CRITICAL();
    for (usPos = 0; usPos < AS608_INDEX_BYTES; usPos++) {
        ucIndexMap[usPos] = ucMap[usPos];
    }
    taskEXIT_CRITICAL();

    prvSendEvent(AS608_EVT_INDEX_READY, usCount, 0);
}

static void vTaskAS608(void *pvParameters)
{
    AS608_State   eState = AS608_STATE_SCAN;
    AS608_Command xCmd;

    (void)pvParameters;

    prvStartup();

    for (;;)
    {
        if (eState == AS608_STATE_PAUSED) {
            if (xQueueReceive(xCmdQueue, &xCmd, portMAX_DELAY) == pdPASS) {
                prvHandleCommand(&xCmd, &eState);
            }
        } else {
            if (xQueueReceive(xCmdQueue, &xCmd, 0) == pdPASS) {
                prvHandleCommand(&xCmd, &eState);
            } else {
                prvScanOnce(&eState);
            }
        }
    }
}

QueueHandle_t xTaskAS608EventQueue(void)
{
    return xEventQueue;
}
