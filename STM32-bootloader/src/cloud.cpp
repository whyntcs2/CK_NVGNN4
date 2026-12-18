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

#define CLOUD_TASK_STACK    8192U
#define CLOUD_TASK_PRIO     1U
#define MQTT_MSG_MAX        (4U + LOG_DATA_MAX)
#define MQTT_READ_BUF       512U
#define MQTT_WRITE_BUF      (COMM_PAYLOAD_MAX + 64U)
#define MQTT_KEEPALIVE_S    10
#define MQTT_TIMEOUT_MS     10000

static volatile uint8_t ucState = CLOUD_STATE_UNKNOWN;

static SemaphoreHandle_t xUsersMutex = NULL;
static CloudMsg   xNames[NAMES_MAX];
static uint32_t   ulNamesValid = 0;
static uint32_t   ulNamesDirty = 0;
static uint32_t   ulUsersOkMs = 0;
static uint32_t   ulUsersPushMs = 0;

static StoredLog xBatch[CLOUD_BATCH];

static QueueHandle_t xCmdQueue = NULL;
static QueueHandle_t xResultQueue = NULL;
static CloudMsg      xStatus;
static uint8_t       ucStatusNew = 0;

static uint8_t          ucMqttOn = 0;
static WiFiClientSecure xMqttNet;
static MQTTClient       xMqtt(MQTT_READ_BUF, MQTT_WRITE_BUF);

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

int cloud_take_name(CloudMsg *out, uint32_t ulStmBoot)
{
    int     r = 0;
    uint8_t i;

    if (xUsersMutex == NULL) {
        return 0;
    }
    xSemaphoreTake(xUsersMutex, portMAX_DELAY);
    if (millis() - ulUsersPushMs >= USERS_RESEND_MS) {
        ulUsersPushMs = millis();
        ulNamesDirty |= ulNamesValid;
    }
    for (i = 0; i < NAMES_MAX && r == 0; i++) {
        if (ulNamesDirty & (1UL << i)) {
            ulNamesDirty &= ~(1UL << i);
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
        xStatus     = xMsg;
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

static void vTaskCloud(void *pvParameters)
{
    uint32_t ulNextLog   = 0;
    uint32_t ulNextConn  = 0;
    uint32_t ulRetry         = CLOUD_RETRY_MIN_MS;
    uint32_t ulConnRetry     = CLOUD_RETRY_MIN_MS;
    uint32_t ulNow;
    uint8_t  ucEverConnected = 0;
    uint8_t  ucConnFails     = 0;

    (void)pvParameters;
    Serial.println("[CLOUD] Task cloud chay");
    xMqttNet.setCACert(MQTT_CA_PEM);
    xMqtt.begin(MQTT_HOST, MQTT_PORT, xMqttNet);
    xMqtt.setOptions(MQTT_KEEPALIVE_S, true, MQTT_TIMEOUT_MS);
    xMqtt.setWill(MQTT_TOPIC_ONLINE, "0", true, 1);
    xMqtt.onMessageAdvanced(prvOnMessage);

    for (;;) {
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
        ulNow = millis();

        if (xMqtt.connected()) {
            xMqtt.loop();
        } else if (net_epoch() == 0U) {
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

static int prvPublishLogs(void)
{
    static uint8_t ucMsg[MQTT_MSG_MAX];
    uint16_t n, i, sent = 0U;
    int      iOk = 1;

    n = log_store_peek(xBatch, CLOUD_BATCH);
    for (i = 0; i < n; i++) {
        Comm_PutLe(ucMsg, xBatch[i].rx_epoch, 4);
        memcpy(ucMsg + 4, xBatch[i].data, xBatch[i].len);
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
            ucStatusNew = 1;
        }
        xSemaphoreGive(xUsersMutex);
        return 0;
    }
    return 1;
}

static void prvOnMessage(MQTTClient *pxClient, char cTopic[], char cBytes[], int iLen)
{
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
