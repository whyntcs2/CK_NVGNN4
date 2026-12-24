/**
  ******************************************************************************
  * @file    net.cpp
  * @brief   Kết nối WiFi và đồng bộ giờ qua NTP.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include "net.h"
#include "config.h"

/* Private variables ---------------------------------------------------------*/
static uint8_t ucLastWifi = 0xFF; /*!< Trạng thái WiFi lần trước, 0xFF: chưa biết */
static uint8_t ucTimeShown = 0;   /*!< 1: đã in thông báo có giờ */

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Bắt đầu kết nối WiFi. Không chờ kết nối xong.
  * @param  None
  * @retval None
  */
void net_init(void)
{
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
#if WIFI_LOW_TX_POWER
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
#endif
    Serial.printf("[NET] Dang ket noi WiFi \"%s\"...\n", WIFI_SSID);
}

/**
  * @brief  Bắt đầu đồng bộ giờ NTP. Task cloud gọi 1 lần khi vừa có WiFi, trước khi kết nối MQTT.
  * @note   Lần hostByName() đầu tiên xóa cache DNS mà không khóa lwIP: nếu NTP đang tra DNS
  *         thì ESP32 bị assert và khởi động lại. Vì vậy phải gọi nó trước khi bật NTP.
  * @param  None
  * @retval None
  */
void net_time_start(void)
{
    IPAddress xIp;

    (void)WiFi.hostByName(NTP_SERVER_1, xIp);
    configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2); /* Dùng giờ UTC, chỉ cộng múi giờ khi hiển thị */
}

/**
  * @brief  In ra Serial khi trạng thái WiFi thay đổi hoặc vừa có giờ.
  * @param  None
  * @retval None
  */
void net_poll(void)
{
    uint8_t ucNow = net_wifi_ok();

    if (ucNow != ucLastWifi) {
        ucLastWifi = ucNow;
        if (ucNow) {
            Serial.printf("[NET] WiFi OK, IP %s  -> trang nap firmware: http://%s/\n",
                          WiFi.localIP().toString().c_str(), WiFi.localIP().toString().c_str());
        } else {
            Serial.println("[NET] Mat WiFi (tu ket noi lai)");
        }
    }
    if (!ucTimeShown && net_epoch() != 0) {
        ucTimeShown = 1;
        Serial.printf("[NET] Da dong bo gio NTP: epoch %lu\n", (unsigned long)net_epoch());
    }
}

/**
  * @brief  Kiểm tra kết nối WiFi.
  * @param  None
  * @retval 1 nếu đang kết nối, 0 nếu không.
  */
uint8_t net_wifi_ok(void)
{
    return (WiFi.status() == WL_CONNECTED) ? 1 : 0;
}

/**
  * @brief  Lấy giờ UTC hiện tại.
  * @param  None
  * @retval Số giây tính từ 01/01/1970, 0 nếu chưa đồng bộ giờ.
  */
uint32_t net_epoch(void)
{
    time_t t = time(NULL);
    return (t >= (time_t)EPOCH_VALID_MIN) ? (uint32_t)t : 0;
}

/**
  * @brief  Lấy địa chỉ IP dạng chuỗi.
  * @param  pcOut: bộ đệm nhận chuỗi, rỗng nếu không có WiFi
  * @param  uxCap: kích thước bộ đệm.
  * @retval None
  */
void net_ip(char *pcOut, size_t uxCap)
{
    if (uxCap == 0U) {
        return;
    }
    if (net_wifi_ok()) {
        IPAddress ip = WiFi.localIP();
        snprintf(pcOut, uxCap, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    } else {
        pcOut[0] = '\0';
    }
}
