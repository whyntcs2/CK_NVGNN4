/* Task cloud: MQTT qua TLS (HiveMQ Cloud), ESP32 khong co khoa AES nao.
 *
 * Log: publish QoS 1 len MQTT_TOPIC_EVENT, payload = rx_epoch (LE4) + payload khung LOG nguyen ban
 *   (header ro + AccessEvent ma hoa AES-GCM + tag). Edge giai ma, chong phat lai, ghi Google Sheet.
 *   Log chi bi xoa khoi LittleFS khi broker tra PUBACK.
 * Bang ten: subscribe QoS 1 MQTT_TOPIC_USERS = door/01/users/+ (moi nguoi 1 topic retained, ket noi lai la
 *   nhan lai). Payload = IV (byte cuoi = ID) + UserName ma hoa bang khoa chieu xuong + tag. ESP32 giu ban moi
 *   nhat cua tung ID, chuyen nguyen xuong STM32 (khung USER); STM32 kiem tra tag, boot ID, chong phat lai.
 * Dieu khien tu xa: lenh MQTT_TOPIC_CMD -> hang doi -> loop() chuyen xuong STM32 (khung CMD);
 *   ket qua (CMD_RESULT) -> MQTT_TOPIC_RESULT QoS 1; trang thai khoa (LOCK_STATUS) -> MQTT_TOPIC_STATUS retained.
 *   Tat ca da ma hoa dau cuoi: STM32 kiem tra tag + boot ID + bo dem (chong phat lai), ESP32 chi chuyen.
 * Online: Last Will MQTT_TOPIC_ONLINE = "0" (retained), ket noi xong dang "1". Broker phat Last Will khi
 *   khong nghe ESP32 qua 1.5 x keepalive (10s -> ~15s).
 * TLS kiem tra chung chi server bang ISRG Root X1 (mqtt_ca.h) -> cho NTP xong moi ket noi
 * (chung chi can gio dung de kiem han). Loi -> thu lai sau 10s, 20s, ... 60s.
 * File .cpp vi WiFiClientSecure / MQTTClient cua Arduino la C++; code viet theo kieu C. */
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

#define CLOUD_TASK_STACK    8192U       /* byte (ESP32 tinh stack theo byte); TLS can nhieu stack */
#define CLOUD_TASK_PRIO     1U          /* bang loop() */
#define MQTT_MSG_MAX        (4U + LOG_DATA_MAX)
#define MQTT_READ_BUF       512U        /* 1 ban tin <= 192 byte + topic + header MQTT */
#define MQTT_KEEPALIVE_S    10          /* Last Will phat sau ~15s mat ket noi */
#define MQTT_TIMEOUT_MS     5000        /* cho CONNACK / SUBACK / PUBACK */

static volatile uint8_t ucState = CLOUD_STATE_UNKNOWN;

static SemaphoreHandle_t xUsersMutex = NULL;
static CloudMsg   xNames[NAMES_MAX];    /* ban tin ten moi nhat cua tung ID (task cloud ghi, loop() doc) */
static uint32_t   ulNamesValid = 0;     /* bit i: da co ban tin cua ID i */
static uint32_t   ulNamesDirty = 0;     /* bit i: can chuyen xuong STM32 */
static uint32_t   ulUsersOkMs = 0;      /* millis() lan nhan ban tin ten gan nhat */
static uint32_t   ulUsersPushMs = 0;    /* millis() lan danh dau gui lai ca bang gan nhat */

static StoredLog xBatch[CLOUD_BATCH];

static QueueHandle_t xCmdQueue = NULL;      /* MQTT -> loop() -> STM32 */
static QueueHandle_t xResultQueue = NULL;   /* STM32 -> task cloud -> MQTT */
static CloudMsg      xStatus;               /* DoorStatus moi nhat chua dang (xUsersMutex) */
static uint8_t       ucStatusNew = 0;

static uint8_t          ucMqttOn = 0;   /* da dien MQTT_HOST */
static WiFiClientSecure xMqttNet;
static MQTTClient       xMqtt(MQTT_READ_BUF, MQTT_MSG_MAX + 64);

static void vTaskCloud(void *pvParameters);
static int  prvMqttConnect(void);
static int  prvPublishLogs(void);
static void prvOnMessage(MQTTClient *pxClient, char cTopic[], char cBytes[], int iLen);
static int  prvPublishUp(void);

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

uint8_t cloud_state(void)
{
    return ucState;
}

int cloud_take_name(CloudMsg *out)
{
    int     r = 0;
    uint8_t i;

    if (xUsersMutex == NULL) {
        return 0;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    /* STM32 khong bao da nhan: gui lai ca bang dinh ky 10 phut cho chac (ban cu STM32 tu bo vi T khong moi hon) */
    if (millis() - ulUsersPushMs >= USERS_RESEND_MS) {
        ulUsersPushMs = millis();
        ulNamesDirty |= ulNamesValid;
    }
    for (i = 0; i < NAMES_MAX && r == 0; i++) {
        if (ulNamesDirty & (1UL << i)) {
            ulNamesDirty &= ~(1UL << i);
            *out = xNames[i];
            r = 1;
        }
    }
    xSemaphoreGive(xUsersMutex);
    return r;
}

void cloud_resend_names(void)
{
    if (xUsersMutex == NULL) {
        return;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    ulNamesDirty |= ulNamesValid;
    xSemaphoreGive(xUsersMutex);
}

int cloud_take_cmd(CloudMsg *out)
{
    return (xCmdQueue != NULL && xQueueReceive(xCmdQueue, out, 0) == pdPASS) ? 1 : 0;
}

void cloud_put_up(uint8_t type, const uint8_t *data, uint16_t len)
{
    CloudMsg xMsg;

    if (xResultQueue == NULL || len == 0U || len > sizeof(xMsg.data)) {
        return;
    }
    xMsg.type = type;
    xMsg.len  = (uint8_t)len;
    memcpy(xMsg.data, data, len);
    if (type == COMM_LOCK_STATUS) {
        xSemaphoreTake(xUsersMutex, portMAX_DELAY);
        xStatus     = xMsg;                     /* chi can ban moi nhat */
        ucStatusNew = 1;
        xSemaphoreGive(xUsersMutex);
    } else if (xQueueSend(xResultQueue, &xMsg, 0) != pdPASS) {
        Serial.println("[MQTT] Hang doi ket qua lenh day: bo (Edge se khong thay ket qua)");
    }
}


int cloud_users_info(uint16_t *pusCount, uint32_t *pulAgeSec)
{
    int     r = 0;
    uint8_t i;

    if (xUsersMutex == NULL) {
        return 0;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    if (ulNamesValid != 0U) {
        /* ESP32 khong doc duoc ten; ten rong (xoa) chi con Protobuf id <= 2 byte -> khong dem */
        *pusCount = 0;
        for (i = 0; i < NAMES_MAX; i++) {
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

/* ================== Task ================== */

static void vTaskCloud(void *pvParameters)
{
    uint32_t ulNextLog   = 0;                   /* millis() duoc phep gui log lan toi */
    uint32_t ulNextConn  = 0;                   /* millis() duoc phep thu ket noi lai */
    uint32_t ulRetry     = CLOUD_RETRY_MIN_MS;
    uint32_t ulConnRetry = CLOUD_RETRY_MIN_MS;
    uint32_t ulNow;

    (void)pvParameters;
    Serial.println("[CLOUD] Task cloud chay");
    xMqttNet.setCACert(MQTT_CA_PEM);
    xMqtt.begin(MQTT_HOST, MQTT_PORT, xMqttNet);
    xMqtt.setOptions(MQTT_KEEPALIVE_S, true, MQTT_TIMEOUT_MS);
    xMqtt.onMessageAdvanced(prvOnMessage);

    for (;;) {
        if (!net_wifi_ok()) {
            vTaskDelay(1000 / portTICK_PERIOD_MS);  /* portTICK_PERIOD_MS = ten ESP-IDF cua portTICK_RATE_MS */
            continue;
        }
        ulNow = millis();

        /* Giu ket noi luon (de nhan bang ten), khong chi luc co log */
        if (xMqtt.connected()) {
            xMqtt.loop();                           /* PINGREQ + nhan bang ten (goi prvOnMessage) */
        } else if ((int32_t)(ulNow - ulNextConn) >= 0) {
            if (prvMqttConnect()) {
                ulConnRetry = CLOUD_RETRY_MIN_MS;
            } else {
                ucState     = CLOUD_STATE_ERROR;
                ulNextConn  = millis() + ulConnRetry;
                ulConnRetry = (ulConnRetry * 2UL > CLOUD_RETRY_MAX_MS) ? CLOUD_RETRY_MAX_MS : ulConnRetry * 2UL;
            }
        }

        /* Ket qua lenh + trang thai khoa: gui ngay khi co ket noi */
        if (xMqtt.connected() && !prvPublishUp()) {
            ucState = CLOUD_STATE_ERROR;
        }

        /* Log: con log cho va da het thoi gian cho thu lai */
        if (xMqtt.connected() && log_store_count() > 0U && (int32_t)(ulNow - ulNextLog) >= 0) {
            if (prvPublishLogs()) {
                ulRetry   = CLOUD_RETRY_MIN_MS;
                ulNextLog = millis();               /* con log thi gui lo tiep ngay */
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

/* ================== MQTT ================== */

/* Ket noi + subscribe bang ten. 1: OK */
static int prvMqttConnect(void)
{
    if (net_epoch() == 0U) {
        return 0;                   /* chua co gio NTP: TLS se bao chung chi "chua hieu luc" */
    }
    xMqtt.setWill(MQTT_TOPIC_ONLINE, "0", true, 1);   /* broker dang thay khi ESP32 mat ket noi */
    if (!xMqtt.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
        Serial.printf("[MQTT] Ket noi loi (err %d, rc %d)\n", (int)xMqtt.lastError(), (int)xMqtt.returnCode());
        return 0;
    }
    if (!xMqtt.subscribe(MQTT_TOPIC_USERS, 1) || !xMqtt.subscribe(MQTT_TOPIC_CMD, 1) ||
        !xMqtt.publish(MQTT_TOPIC_ONLINE, "1", true, 1)) {
        Serial.printf("[MQTT] Subscribe / bao online loi (err %d)\n", (int)xMqtt.lastError());
        xMqtt.disconnect();
        return 0;
    }
    ucState = CLOUD_STATE_OK;
    Serial.printf("[MQTT] Da ket noi %s, nghe %s + %s\n", MQTT_HOST, MQTT_TOPIC_USERS, MQTT_TOPIC_CMD);
    return 1;
}

/* Day toi da CLOUD_BATCH log cu nhat, xoa tung log ngay khi broker tra PUBACK */
static int prvPublishLogs(void)
{
    static uint8_t ucMsg[MQTT_MSG_MAX];
    uint16_t n, i;

    n = log_store_peek(xBatch, CLOUD_BATCH);
    for (i = 0; i < n; i++) {
        Comm_PutLe(ucMsg, xBatch[i].rx_epoch, 4);
        memcpy(ucMsg + 4, xBatch[i].data, xBatch[i].len);
        if (!xMqtt.publish(MQTT_TOPIC_EVENT, (const char *)ucMsg, (int)(4U + xBatch[i].len), false, 1)) {
            Serial.printf("[MQTT] Publish loi (err %d)\n", (int)xMqtt.lastError());
            ucState = CLOUD_STATE_ERROR;
            return 0;
        }
        log_store_drop(1);          /* broker da nhan (PUBACK); log trung do gui lai thi Edge tu bo */
    }
    ucState = CLOUD_STATE_OK;
    if (n > 0U) {
        Serial.printf("[MQTT] Da gui %u log, con %u\n", (unsigned)n, (unsigned)log_store_count());
    }
    return 1;
}

/* Ket qua lenh (QoS 1) va trang thai khoa (retained). 0: publish loi, ban tin con lai gui lan sau */
static int prvPublishUp(void)
{
    CloudMsg xMsg;
    uint8_t  ucHave;

    while (xQueuePeek(xResultQueue, &xMsg, 0) == pdPASS) {
        if (!xMqtt.publish(MQTT_TOPIC_RESULT, (const char *)xMsg.data, xMsg.len, false, 1)) {
            return 0;
        }
        xQueueReceive(xResultQueue, &xMsg, 0);
        Serial.printf("[MQTT] Da gui ket qua lenh (%u byte ma hoa)\n", (unsigned)xMsg.len);
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    ucHave = ucStatusNew;
    xMsg   = xStatus;
    ucStatusNew = 0;
    xSemaphoreGive(xUsersMutex);
    if (ucHave && !xMqtt.publish(MQTT_TOPIC_STATUS, (const char *)xMsg.data, xMsg.len, true, 1)) {
        xSemaphoreTake(xUsersMutex, portMAX_DELAY);
        if (!ucStatusNew) {
            ucStatusNew = 1;                    /* chua co ban moi hon: gui lai ban nay */
        }
        xSemaphoreGive(xUsersMutex);
        return 0;
    }
    return 1;
}


/* Chay trong xMqtt.loop() / connect() / publish() cua task cloud */
static void prvOnMessage(MQTTClient *pxClient, char cTopic[], char cBytes[], int iLen)
{
    size_t uxPrefix = strlen(MQTT_TOPIC_USERS) - 1U;    /* "door/01/users/" (bo '+') */
    char  *pcEnd;
    long   lId;

    (void)pxClient;
    if (strcmp(cTopic, MQTT_TOPIC_CMD) == 0) {
        CloudMsg xCmd;
        /* IV 12 + it nhat 1 byte + tag 16, vua 1 khung USART1; noi dung do STM32 kiem tra */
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
        return;                                 /* ban tin rong: retained da bi xoa */
    }
    lId = strtol(cTopic + uxPrefix, &pcEnd, 10);
    /* ID 0..31 tren topic phai trung byte cuoi IV; IV 12 + Protobuf (>= 0 byte) + tag 16 */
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
