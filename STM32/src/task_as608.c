/**
  ******************************************************************************
  * @file    task_as608.c
  * @brief   Task AS608: quét vân tay liên tục và thực hiện các lệnh đăng ký, xóa, tra.
  *          Chỉ task này được gọi thư viện as608.c.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_as608.h"
#include "as608.h"
#include "uart.h"                  
#include "task.h"
#include "queue.h"

/* Private define ------------------------------------------------------------*/
#define AS608_TASK_STACK        256   /*!< Đơn vị word (4 byte) */
#define AS608_CMD_QUEUE_LEN     4     /*!< Số lệnh chờ tối đa */
#define AS608_EVT_QUEUE_LEN     8     /*!< Số sự kiện chờ tối đa */
#define AS608_BOOT_DELAY_MS     300   /*!< Chờ module khởi động */
#define AS608_RETRY             3     /*!< Số lần thử trước khi báo lỗi */
#define AS608_RETRY_DELAY_MS    100   /*!< Thời gian giữa các lần thử */
#define AS608_SCAN_PERIOD_MS    250   /*!< Chu kỳ quét khi không có ngón tay */
#define AS608_POLL_MS           100   /*!< Chu kỳ kiểm tra khi chờ đặt / nhấc tay */
#define AS608_REMOVE_TIMEOUT_MS 5000  /*!< Thời gian chờ nhấc tay sau khi quét */
#define AS608_ERROR_BACKOFF_MS  1000  /*!< Thời gian nghỉ khi mất giao tiếp */
#define AS608_ENROLL_TIMEOUT_MS 10000 /*!< Thời gian chờ mỗi bước đăng ký */

/* Private typedef -----------------------------------------------------------*/
/**
  * @brief  Trạng thái của task
  */
typedef enum {
    AS608_STATE_SCAN = 0, /*!< Đang quét vân tay */
    AS608_STATE_PAUSED    /*!< Tạm dừng, chỉ chờ lệnh */
} AS608_State;

/**
  * @brief  Kết quả của 1 bước có chờ người dùng
  */
typedef enum {
    AS608_WAIT_OK = 0,  /*!< Hoàn thành */
    AS608_WAIT_TIMEOUT, /*!< Hết giờ */
    AS608_WAIT_CANCEL,  /*!< Bị hủy bằng AS608_CMD_CANCEL */
    AS608_WAIT_COMM     /*!< Lỗi giao tiếp */
} AS608_WaitResult;

/* Private variables ---------------------------------------------------------*/
static QueueHandle_t xCmdQueue   = NULL; /*!< Lệnh từ task điều khiển */
static QueueHandle_t xEventQueue = NULL; /*!< Sự kiện gửi cho task điều khiển */

static uint8_t       ucIndexMap[AS608_INDEX_BYTES]; /*!< Bit i bằng 1: ID i có vân tay */

/* Private function prototypes -----------------------------------------------*/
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

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Tạo hàng đợi và task AS608.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu hết heap.
  */
BaseType_t xTaskAS608Create(UBaseType_t uxPriority)
{
    xCmdQueue   = xQueueCreate(AS608_CMD_QUEUE_LEN, sizeof(AS608_Command));
    xEventQueue = xQueueCreate(AS608_EVT_QUEUE_LEN, sizeof(AS608_Event));
    if (xCmdQueue == NULL || xEventQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskAS608, "AS608", AS608_TASK_STACK, NULL, uxPriority, NULL);
}

/**
  * @brief  Gửi 1 lệnh cho task AS608.
  * @param  eCmd: loại lệnh AS608_CMD_xxx
  * @param  usId: ID đi kèm, 0 nếu lệnh không cần
  * @param  xTicksToWait: thời gian chờ khi hàng đợi đầy.
  * @retval pdPASS nếu đã gửi, errQUEUE_FULL nếu hàng đợi đầy.
  */
BaseType_t xTaskAS608SendCommand(AS608_CmdType eCmd, uint16_t usId, TickType_t xTicksToWait)
{
    AS608_Command xCmd;

    xCmd.eCmd = eCmd;
    xCmd.usId = usId;
    /* Lệnh hủy được đưa lên đầu hàng đợi để có tác dụng ngay */
    if (eCmd == AS608_CMD_CANCEL) {
        return xQueueSendToFront(xCmdQueue, &xCmd, xTicksToWait);
    }
    return xQueueSendToBack(xCmdQueue, &xCmd, xTicksToWait);
}

/**
  * @brief  Lấy 1 sự kiện của task AS608.
  * @param  pxEvent: nơi ghi sự kiện
  * @param  xTicksToWait: thời gian chờ tối đa.
  * @retval pdPASS nếu có sự kiện, pdFAIL nếu hết giờ.
  */
BaseType_t xTaskAS608GetEvent(AS608_Event *pxEvent, TickType_t xTicksToWait)
{
    return xQueueReceive(xEventQueue, pxEvent, xTicksToWait);
}

/**
  * @brief  Kiểm tra ID có vân tay, theo lần đọc danh sách gần nhất.
  * @param  usId: ID cần kiểm tra.
  * @retval pdTRUE nếu có, pdFALSE nếu không.
  */
BaseType_t xTaskAS608HasId(uint16_t usId)
{
    if (usId >= AS608_MAX_ID) {
        return pdFALSE;
    }
    return ((ucIndexMap[usId / 8U] & (1U << (usId % 8U))) != 0U) ? pdTRUE : pdFALSE;
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Gửi 1 sự kiện, không chờ nếu hàng đợi đầy.
  * @param  eType: loại sự kiện
  * @param  usId: ID hoặc số lượng
  * @param  usValue: giá trị kèm theo.
  * @retval None
  */
static void prvSendEvent(AS608_EventType eType, uint16_t usId, uint16_t usValue)
{
    AS608_Event xEvent;

    xEvent.eType   = eType;
    xEvent.usId    = usId;
    xEvent.usValue = usValue;
    xQueueSendToBack(xEventQueue, &xEvent, 0);
}

/**
  * @brief  Đếm số mẫu vân tay đang lưu trong module.
  * @param  pusCount: số mẫu, chỉ hợp lệ khi trả về IdxTbl_OK.
  * @retval Kết quả đọc bảng chỉ mục.
  */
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

/**
  * @brief  Chờ module khởi động, kiểm tra giao tiếp và báo READY hoặc ERROR.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Thực hiện 1 lệnh lấy từ hàng đợi.
  * @param  pxCmd: lệnh cần thực hiện
  * @param  peState: trạng thái của task, có thể bị thay đổi.
  * @retval None
  */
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
    case AS608_CMD_CANCEL: /* Không có việc nào đang chạy nên không cần hủy */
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

/**
  * @brief  Chờ người dùng nhấc tay để không quét lại cùng 1 lần đặt.
  * @note   Kết thúc sớm khi có lệnh PAUSE.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Quét vân tay 1 lần và gửi kết quả.
  * @param  peState: trạng thái của task, có thể bị thay đổi bởi lệnh nhận được.
  * @retval None
  */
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
        /* Đã báo lỗi trước đó mà nay giao tiếp lại được: báo READY */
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
        /* Chờ đến chu kỳ quét sau, có lệnh thì làm ngay */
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
        /* Lỗi giao tiếp: chỉ báo 1 lần khi đã sai liên tiếp AS608_RETRY lần */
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

/**
  * @brief  Chờ một khoảng thời gian, đồng thời kiểm tra lệnh hủy.
  * @param  usWaitMs: thời gian chờ, đơn vị ms.
  * @retval pdTRUE nếu có lệnh hủy, pdFALSE nếu không.
  */
static BaseType_t prvCheckCancel(uint16_t usWaitMs)
{
    AS608_Command xCmd;

    if (xQueuePeek(xCmdQueue, &xCmd, usWaitMs / portTICK_RATE_MS) == pdPASS) {
        if (xCmd.eCmd == AS608_CMD_CANCEL) {
            xQueueReceive(xCmdQueue, &xCmd, 0);
            return pdTRUE;
        }
        /* Lệnh khác được giữ trong hàng đợi, vẫn phải chờ để không quét dồn dập */
        vTaskDelay(usWaitMs / portTICK_RATE_MS);
    }
    return pdFALSE;
}

/**
  * @brief  Chờ đặt tay, chụp ảnh và tạo đặc trưng vào CharBuffer.
  * @param  ucBuffer: CharBuffer nhận đặc trưng: 1 hoặc 2.
  * @retval Kết quả của bước AS608_WaitResult.
  */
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
            eImg = GenImg_IMG_FAIL; /* Không đủ đặc trưng cũng coi là ảnh xấu */
        }

        if (eImg == GenImg_IMG_FAIL) {
            /* Chỉ báo ảnh xấu 1 lần cho mỗi lần chờ */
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

/**
  * @brief  Chờ nhấc tay trong lúc đăng ký, có thể bị hủy.
  * @param  None
  * @retval Kết quả của bước AS608_WaitResult.
  */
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

/**
  * @brief  Gửi sự kiện kết thúc đăng ký khi 1 bước không hoàn thành.
  * @param  eWait: kết quả của bước bị hỏng.
  * @retval None
  */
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

/**
  * @brief  Đăng ký vân tay vào 1 ID: đặt tay 2 lần, ghép mẫu rồi lưu.
  * @param  usTargetId: ID sẽ lưu mẫu
  * @param  ucIsReenroll: 1: đăng ký lại cho ID đã có, 0: đăng ký mới.
  * @retval None
  */
static void prvEnrollTo(uint16_t usTargetId, uint8_t ucIsReenroll)
{
    Search_Status    eSearch;
    Enroll_Status    eSave;
    AS608_WaitResult eWait;
    uint16_t         usDupId = 0;
    uint16_t         usScore = 0;

    /* Bước 1: đặt tay lần 1 */
    prvSendEvent(AS608_EVT_ENROLL_STEP, usTargetId, AS608_STEP_PLACE_1);
    eWait = prvCapture(1);
    if (eWait != AS608_WAIT_OK) {
        prvEnrollEnd(eWait);
        return;
    }

    /* Bước 2: ngón tay đã thuộc ID khác thì từ chối */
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

    /* Bước 3: nhấc tay ra */
    prvSendEvent(AS608_EVT_ENROLL_STEP, usTargetId, AS608_STEP_REMOVE);
    eWait = prvWaitRemoveCancel();
    if (eWait != AS608_WAIT_OK) {
        prvEnrollEnd(eWait);
        return;
    }

    /* Bước 4: đặt lại đúng ngón đó */
    prvSendEvent(AS608_EVT_ENROLL_STEP, usTargetId, AS608_STEP_PLACE_2);
    eWait = prvCapture(2);
    if (eWait != AS608_WAIT_OK) {
        prvEnrollEnd(eWait);
        return;
    }

    /* Bước 5: ghép 2 lần đặt thành 1 mẫu và lưu vào module */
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

/**
  * @brief  Đăng ký vân tay mới vào ID trống đầu tiên.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Đăng ký lại vân tay cho ID đã có.
  * @param  usId: ID cần đăng ký lại.
  * @retval None
  */
static void prvReenroll(uint16_t usId)
{
    if (usId >= AS608_LIB_SIZE) {
        prvSendEvent(AS608_EVT_ENROLL_FAIL, usId, AS608_FAIL_INVALID_ID);
        return;
    }
    prvEnrollTo(usId, 1);
}

/**
  * @brief  Tra ngón tay thuộc ID nào, không mở cửa.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Xóa vân tay của 1 ID.
  * @param  usId: ID cần xóa.
  * @retval None
  */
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

/**
  * @brief  Đọc danh sách ID đang có vân tay vào ucIndexMap.
  * @param  None
  * @retval None
  */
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

    /* Đọc vào mảng tạm, chỉ dùng khi đã đọc đủ các trang */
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

    /* Chép trong vùng găng để task khác không đọc phải danh sách dở dang */
    taskENTER_CRITICAL();
    for (usPos = 0; usPos < AS608_INDEX_BYTES; usPos++) {
        ucIndexMap[usPos] = ucMap[usPos];
    }
    taskEXIT_CRITICAL();

    prvSendEvent(AS608_EVT_INDEX_READY, usCount, 0);
}

/**
  * @brief  Vòng lặp của task: ưu tiên lệnh, không có lệnh thì quét vân tay.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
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

/**
  * @brief  Lấy hàng đợi sự kiện để đưa vào Queue Set.
  * @param  None
  * @retval Hàng đợi sự kiện, NULL nếu chưa tạo task.
  */
QueueHandle_t xTaskAS608EventQueue(void)
{
    return xEventQueue;
}
