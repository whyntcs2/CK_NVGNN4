/**
  ******************************************************************************
  * @file    cloud.cpp
  * @brief   Task cloud: giữ kết nối MQTT qua TLS, gửi dữ liệu của STM32 lên Edge và nhận
  *          tên người dùng, lệnh từ xa. Nội dung được mã hóa giữa STM32 và Edge, ở đây chỉ chuyển tiếp.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <MQTTClient.h>
#include "cloud.h"
#include "config.h"
#include "net.h"
#include "log_store.h"
#include "comm_protocol.h"
#include "mqtt_ca.h"

/* Private define ------------------------------------------------------------*/
#define CLOUD_TASK_STACK    8192U                    /*!< Đơn vị byte (khác với FreeRTOS trên STM32) */
#define CLOUD_TASK_PRIO     1U                       /*!< Mức ưu tiên của task */
#define MQTT_MSG_MAX        (4U + LOG_DATA_MAX)      /*!< 4 byte giờ nhận + log đã mã hóa */
#define MQTT_READ_BUF       512U                     /*!< Bộ đệm nhận của thư viện MQTT */
#define MQTT_WRITE_BUF      (COMM_PAYLOAD_MAX + 64U) /*!< Bộ đệm gửi, chừa chỗ cho topic và header */
#define MQTT_KEEPALIVE_S    10                       /*!< Chu kỳ giữ kết nối */
#define MQTT_TIMEOUT_MS     10000                    /*!< Thời gian chờ trả lời của broker */

/* Private variables ---------------------------------------------------------*/
static volatile uint8_t ucState = CLOUD_STATE_UNKNOWN; /*!< Trạng thái kết nối CLOUD_STATE_xxx */

static SemaphoreHandle_t xUsersMutex = NULL; /*!< Bảo vệ bảng tên và xStatus */
static CloudMsg   xNames[NAMES_MAX];         /*!< Bản tin tên mới nhất của từng ID */
static uint32_t   ulNamesValid = 0;          /*!< Bit i bằng 1: đã có tên của ID i */
static uint32_t   ulNamesDirty = 0;          /*!< Bit i bằng 1: cần gửi tên của ID i cho STM32 */
static uint32_t   ulUsersOkMs = 0;           /*!< Lần nhận tên gần nhất */
static uint32_t   ulUsersPushMs = 0;         /*!< Lần gửi lại toàn bộ bảng tên gần nhất */

static StoredLog xBatch[CLOUD_BATCH]; /*!< Các log đang gửi, đặt static để không tốn stack */

static QueueHandle_t xCmdQueue = NULL;    /*!< Lệnh từ xa chờ chuyển xuống STM32 */
static QueueHandle_t xResultQueue = NULL; /*!< Kết quả lệnh chờ gửi lên MQTT */
static CloudMsg      xStatus;             /*!< Trạng thái cửa mới nhất */
static uint8_t       ucStatusNew = 0;     /*!< 1: xStatus chưa được gửi */

static uint8_t          ucMqttOn = 0; /*!< 1: đã điền địa chỉ broker */
static WiFiClientSecure xMqttNet;     /*!< Kết nối TLS */
static MQTTClient       xMqtt(MQTT_READ_BUF, MQTT_WRITE_BUF);

/* Private function prototypes -----------------------------------------------*/
static void vTaskCloud(void *pvParameters);
static int  prvMqttConnect(void);
static int  prvPublishLogs(void);
static void prvOnMessage(MQTTClient *pxClient, char cTopic[], char cBytes[], int iLen);
static int  prvPublishUp(void);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Tạo mutex, hàng đợi và task cloud.
  * @param  None
  * @retval 1 nếu thành công, 0 nếu lỗi hoặc chưa cấu hình MQTT.
  */
int cloud_init(void)
{
    xUsersMutex  = xSemaphoreCreateMutex();
    xCmdQueue    = xQueueCreate(4, sizeof(CloudMsg));
    xResultQueue = xQueueCreate(4, sizeof(CloudMsg));
    if (xUsersMutex == NULL || xCmdQueue == NULL || xResultQueue == NULL) {
        return 0;
    }
    ucMqttOn = (strstr(MQTT_HOST, "DAN_CLUSTER_URL") == NULL);
    if (!ucMqttOn) {
        Serial.println("[CLOUD] Chua dien MQTT_HOST (config.h) -> khong gui log / nhan bang ten");
        return 0;
    }
    if (xTaskCreate(vTaskCloud, "cloud", CLOUD_TASK_STACK, NULL, CLOUD_TASK_PRIO, NULL) != pdPASS) {
        Serial.println("[CLOUD] Khong tao duoc task cloud");
        return 0;
    }
    return 1;
}

/**
  * @brief  Lấy trạng thái kết nối MQTT.
  * @param  None
  * @retval Trạng thái CLOUD_STATE_xxx.
  */
uint8_t cloud_state(void)
{
    return ucState;
}

/**
  * @brief  Lấy 1 tên cần gửi cho STM32.
  * @param  out: nơi ghi bản tin tên
  * @param  ulStmBoot: boot ID hiện tại của STM32, 0 nếu chưa biết.
  * @retval 1 nếu có, 0 nếu không còn tên cần gửi.
  */
int cloud_take_name(CloudMsg *out, uint32_t ulStmBoot)
{
    int     r = 0;
    uint8_t i;

    if (xUsersMutex == NULL) {
        return 0;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    /* Định kỳ gửi lại toàn bộ, phòng khi khung UART bị mất */
    if (millis() - ulUsersPushMs >= USERS_RESEND_MS) {
        ulUsersPushMs = millis();
        ulNamesDirty |= ulNamesValid;
    }
    for (i = 0; i < NAMES_MAX && r == 0; i++) {
        if (ulNamesDirty & (1UL << i)) {
            ulNamesDirty &= ~(1UL << i);
            /* Tên mã hóa cho lần khởi động khác thì STM32 sẽ từ chối, không cần gửi */
            if (ulStmBoot != 0U && (uint32_t)Comm_GetLe(xNames[i].data + 4, 4) != ulStmBoot) {
                continue;
            }
            *out = xNames[i];
            r = 1;
        }
    }
    xSemaphoreGive(xUsersMutex);
    return r;
}

/**
  * @brief  Đánh dấu gửi lại toàn bộ bảng tên cho STM32.
  * @param  None
  * @retval None
  */
void cloud_resend_names(void)
{
    if (xUsersMutex == NULL) {
        return;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    ulNamesDirty |= ulNamesValid;
    xSemaphoreGive(xUsersMutex);
}

/**
  * @brief  Lấy 1 lệnh từ xa cần chuyển xuống STM32.
  * @param  out: nơi ghi lệnh.
  * @retval 1 nếu có, 0 nếu không.
  */
int cloud_take_cmd(CloudMsg *out)
{
    return (xCmdQueue != NULL && xQueueReceive(xCmdQueue, out, 0) == pdPASS) ? 1 : 0;
}

/**
  * @brief  Nhận kết quả lệnh hoặc trạng thái cửa từ STM32 để gửi lên MQTT.
  * @param  type: loại khung COMM_CMD_RESULT hoặc COMM_LOCK_STATUS
  * @param  data: nội dung đã mã hóa
  * @param  len: số byte nội dung.
  * @retval None
  */
void cloud_put_up(uint8_t type, const uint8_t *data, uint16_t len)
{
    CloudMsg xMsg;

    if (xResultQueue == NULL || len == 0U || len > sizeof(xMsg.data)) {
        return;
    }
    xMsg.type = type;
    xMsg.len  = (uint8_t)len;
    memcpy(xMsg.data, data, len);
    /* Trạng thái chỉ cần bản mới nhất, còn kết quả lệnh phải gửi đủ */
    if (type == COMM_LOCK_STATUS) {
        xSemaphoreTake(xUsersMutex, portMAX_DELAY);
        xStatus     = xMsg;
        ucStatusNew = 1;
        xSemaphoreGive(xUsersMutex);
    } else if (xQueueSend(xResultQueue, &xMsg, 0) != pdPASS) {
        Serial.println("[MQTT] Hang doi ket qua lenh day: bo (Edge se khong thay ket qua)");
    }
}

/**
  * @brief  Lấy thông tin bảng tên để hiện trên trang web.
  * @param  pusCount: số người có tên
  * @param  pulAgeSec: số giây từ lần nhận tên gần nhất.
  * @retval 1 nếu đã nhận bảng tên, 0 nếu chưa.
  */
int cloud_users_info(uint16_t *pusCount, uint32_t *pulAgeSec)
{
    int     r = 0;
    uint8_t i;

    if (xUsersMutex == NULL) {
        return 0;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    if (ulNamesValid != 0U) {
        *pusCount = 0;
        for (i = 0; i < NAMES_MAX; i++) {
            /* 28 byte header và tag, 2 byte ID; dài hơn nghĩa là tên không rỗng */
            if ((ulNamesValid & (1UL << i)) && xNames[i].len > 28U + 2U) {
                (*pusCount)++;
            }
        }
        *pulAgeSec = (millis() - ulUsersOkMs) / 1000UL;
        r = 1;
    }
    xSemaphoreGive(xUsersMutex);
    return r;
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: giữ kết nối, gửi kết quả / trạng thái rồi gửi log.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
static void vTaskCloud(void *pvParameters)
{
    uint32_t ulNextLog   = 0;
    uint32_t ulNextConn  = 0;
    uint32_t ulRetry         = CLOUD_RETRY_MIN_MS;
    uint32_t ulConnRetry     = CLOUD_RETRY_MIN_MS;
    uint32_t ulNow;
    uint8_t  ucEverConnected = 0;
    uint8_t  ucConnFails     = 0;
    uint8_t  ucTimeStarted   = 0;

    (void)pvParameters;
    Serial.println("[CLOUD] Task cloud chay");
    /* Chỉ kết nối broker có chứng chỉ hợp lệ; mất kết nối thì broker tự báo online = 0 */
    xMqttNet.setCACert(MQTT_CA_PEM);
    xMqtt.begin(MQTT_HOST, MQTT_PORT, xMqttNet);
    xMqtt.setOptions(MQTT_KEEPALIVE_S, true, MQTT_TIMEOUT_MS);
    xMqtt.setWill(MQTT_TOPIC_ONLINE, "0", true, 1);
    xMqtt.onMessageAdvanced(prvOnMessage);

    for (;;) {
        /* Mất WiFi: đóng kết nối và chờ */
        if (!net_wifi_ok()) {
            if (xMqtt.connected()) {
                xMqtt.disconnect();
            }
            xMqttNet.stop();
            ucState     = ucEverConnected ? CLOUD_STATE_ERROR : CLOUD_STATE_UNKNOWN;
            ulNextConn  = 0;
            ulConnRetry = CLOUD_RETRY_MIN_MS;
            vTaskDelay(1000 / portTICK_PERIOD_MS);
            continue;
        }
        if (!ucTimeStarted) {
            ucTimeStarted = 1;
            net_time_start();
        }
        ulNow = millis();

        if (xMqtt.connected()) {
            xMqtt.loop();
        } else if (net_epoch() == 0U) {
            /* Chưa có giờ thì không kiểm tra được hạn của chứng chỉ TLS */
            ucState = ucEverConnected ? CLOUD_STATE_ERROR : CLOUD_STATE_UNKNOWN;
            vTaskDelay(1000 / portTICK_PERIOD_MS);
            continue;
        } else if ((int32_t)(ulNow - ulNextConn) >= 0) {
            if (prvMqttConnect()) {
                ucEverConnected = 1;
                ucConnFails     = 0;
                ulConnRetry     = CLOUD_RETRY_MIN_MS;
            } else {
                if (ucConnFails < 255U) {
                    ucConnFails++;
                }
                /* Lần đầu hỏng thì thử lại sớm; các lần sau chờ lâu gấp đôi */
                if (!ucEverConnected && ucConnFails == 1U) {
                    ucState    = CLOUD_STATE_UNKNOWN;
                    ulNextConn = millis() + 2000UL;
                } else {
                    ucState     = CLOUD_STATE_ERROR;
                    ulNextConn  = millis() + ulConnRetry;
                    ulConnRetry = (ulConnRetry * 2UL > CLOUD_RETRY_MAX_MS) ? CLOUD_RETRY_MAX_MS : ulConnRetry * 2UL;
                }
            }
        }

        if (xMqtt.connected() && !prvPublishUp()) {
            ucState = CLOUD_STATE_ERROR;
        }

        /* Gửi log; bị lỗi thì chờ rồi thử lại, log vẫn còn trong LittleFS */
        if (xMqtt.connected() && log_store_count() > 0U && (int32_t)(ulNow - ulNextLog) >= 0) {
            if (prvPublishLogs()) {
                ulRetry   = CLOUD_RETRY_MIN_MS;
                ulNextLog = millis();
            } else {
                ulNextLog = millis() + ulRetry;
                Serial.printf("[CLOUD] Gui loi, thu lai sau %lus\n", (unsigned long)(ulRetry / 1000UL));
                ulRetry *= 2UL;
                if (ulRetry > CLOUD_RETRY_MAX_MS) {
                    ulRetry = CLOUD_RETRY_MAX_MS;
                }
            }
        }

        vTaskDelay(200 / portTICK_PERIOD_MS);
    }
}

/**
  * @brief  Kết nối broker, đăng ký topic và báo đang online.
  * @param  None
  * @retval 1 nếu thành công, 0 nếu lỗi.
  */
static int prvMqttConnect(void)
{
    if (net_epoch() == 0U) {
        return 0;
    }
    xMqttNet.stop();
    if (!xMqtt.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
        Serial.printf("[MQTT] Ket noi loi (err %d, rc %d)\n", (int)xMqtt.lastError(), (int)xMqtt.returnCode());
        return 0;
    }
    if (!xMqtt.subscribe(MQTT_TOPIC_USERS, 1) || !xMqtt.subscribe(MQTT_TOPIC_CMD, 1) ||
        !xMqtt.publish(MQTT_TOPIC_ONLINE, "1", true, 1)) {
        Serial.printf("[MQTT] Subscribe / bao online loi (err %d)\n", (int)xMqtt.lastError());
        xMqtt.disconnect();
        xMqttNet.stop();
        return 0;
    }
    ucState = CLOUD_STATE_OK;
    Serial.printf("[MQTT] Da ket noi %s, nghe %s + %s\n", MQTT_HOST, MQTT_TOPIC_USERS, MQTT_TOPIC_CMD);
    return 1;
}

/**
  * @brief  Gửi 1 lượt log lên MQTT, gửi được bao nhiêu thì xóa bấy nhiêu.
  * @param  None
  * @retval 1 nếu gửi hết lượt, 0 nếu lỗi.
  */
static int prvPublishLogs(void)
{
    static uint8_t ucMsg[MQTT_MSG_MAX];
    uint16_t n, i, sent = 0U;
    int      iOk = 1;

    n = log_store_peek(xBatch, CLOUD_BATCH);
    for (i = 0; i < n; i++) {
        /* Bản tin: giờ ESP32 nhận (4 byte)
           log đã mã hóa */
        Comm_PutLe(ucMsg, xBatch[i].rx_epoch, 4);
        memcpy(ucMsg + 4, xBatch[i].data, xBatch[i].len);
        /* QoS 1: chờ broker xác nhận */
        if (!xMqtt.publish(MQTT_TOPIC_EVENT, (const char *)ucMsg, (int)(4U + xBatch[i].len), false, 1)) {
            Serial.printf("[MQTT] Publish loi (err %d)\n", (int)xMqtt.lastError());
            ucState = CLOUD_STATE_ERROR;
            iOk = 0;
            break;
        }
        sent++;
    }
    if (sent > 0U) {
        log_store_drop(sent);
    }
    if (iOk) {
        ucState = CLOUD_STATE_OK;
        if (n > 0U) {
            Serial.printf("[MQTT] Da gui %u log, con %u\n", (unsigned)n, (unsigned)log_store_count());
        }
    }
    return iOk;
}

/**
  * @brief  Gửi kết quả lệnh và trạng thái cửa đang chờ.
  * @param  None
  * @retval 1 nếu không còn gì chờ gửi, 0 nếu lỗi.
  */
static int prvPublishUp(void)
{
    CloudMsg xMsg;
    uint8_t  ucHave;

    while (xQueuePeek(xResultQueue, &xMsg, 0) == pdPASS) {
        if (!xMqtt.publish(MQTT_TOPIC_RESULT, (const char *)xMsg.data, xMsg.len, false, 1)) {
            return 0;
        }
        /* Gửi được rồi mới xóa khỏi hàng đợi */
        xQueueReceive(xResultQueue, &xMsg, 0);
        Serial.printf("[MQTT] Da gui ket qua lenh (%u byte ma hoa)\n", (unsigned)xMsg.len);
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    ucHave = ucStatusNew;
    xMsg   = xStatus;
    ucStatusNew = 0;
    xSemaphoreGive(xUsersMutex);
    /* Trạng thái được broker giữ lại (retained). Gửi lỗi thì đánh dấu gửi lại */
    if (ucHave && !xMqtt.publish(MQTT_TOPIC_STATUS, (const char *)xMsg.data, xMsg.len, true, 1)) {
        xSemaphoreTake(xUsersMutex, portMAX_DELAY);
        if (!ucStatusNew) {
            ucStatusNew = 1;
        }
        xSemaphoreGive(xUsersMutex);
        return 0;
    }
    return 1;
}

/**
  * @brief  Nhận bản tin MQTT: lệnh từ xa hoặc tên người dùng.
  * @note   Thư viện gọi hàm này bên trong xMqtt.loop(), tức là trong task cloud.
  * @param  pxClient: không sử dụng
  * @param  cTopic: topic của bản tin
  * @param  cBytes: nội dung bản tin
  * @param  iLen: số byte nội dung.
  * @retval None
  */
static void prvOnMessage(MQTTClient *pxClient, char cTopic[], char cBytes[], int iLen)
{
    /* Bỏ ký tự '+' ở cuối topic đăng ký */
    size_t uxPrefix = strlen(MQTT_TOPIC_USERS) - 1U;
    char  *pcEnd;
    long   lId;

    (void)pxClient;
    if (strcmp(cTopic, MQTT_TOPIC_CMD) == 0) {
        CloudMsg xCmd;
        if (iLen <= 28 || iLen > (int)sizeof(xCmd.data)) {
            Serial.printf("[MQTT] Bo lenh sai do dai (%d byte)\n", iLen);
            return;
        }
        xCmd.type = COMM_CMD;
        xCmd.len  = (uint8_t)iLen;
        memcpy(xCmd.data, cBytes, (size_t)iLen);
        if (xQueueSend(xCmdQueue, &xCmd, 0) == pdPASS) {
            Serial.printf("[MQTT] Nhan lenh tu Edge (%d byte ma hoa)\n", iLen);
        }
        return;
    }
    if (strncmp(cTopic, MQTT_TOPIC_USERS, uxPrefix) != 0 || iLen <= 0) {
        return;
    }
    /* ID ở cuối topic phải khớp với ID trong IV (byte 11) */
    lId = strtol(cTopic + uxPrefix, &pcEnd, 10);
    if (pcEnd == cTopic + uxPrefix || *pcEnd != '\0' || lId < 0 || lId >= (long)NAMES_MAX ||
        iLen < 28 || iLen > (int)sizeof(xNames[0].data) || (uint8_t)cBytes[11] != (uint8_t)lId) {
        Serial.printf("[MQTT] Bo ban tin ten sai (%s, %d byte)\n", cTopic, iLen);
        return;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    xNames[lId].type = COMM_USER;
    xNames[lId].len  = (uint8_t)iLen;
    memcpy(xNames[lId].data, cBytes, (size_t)iLen);
    ulNamesValid |= 1UL << lId;
    ulNamesDirty |= 1UL << lId;
    ulUsersOkMs   = millis();
    xSemaphoreGive(xUsersMutex);
    Serial.printf("[MQTT] Nhan ten ID %ld (%d byte ma hoa) tu Edge\n", lId, iLen);
}
