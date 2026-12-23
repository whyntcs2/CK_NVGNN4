/**
  ******************************************************************************
  * @file    display.cpp
  * @brief   Hiển thị trạng thái và tiến độ nạp firmware trên OLED 72x40.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include <U8g2lib.h>
#include "display.h"
#include "config.h"
#include "cloud.h"

/* Private variables ---------------------------------------------------------*/
static U8G2_SSD1306_72X40_ER_F_HW_I2C xOled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL_PIN, OLED_SDA_PIN);

static uint32_t ulLastDraw = 0; /*!< Lần vẽ gần nhất, dùng để giới hạn tốc độ vẽ */

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo OLED và hiện màn hình khởi động.
  * @param  None
  * @retval None
  */
void display_init(void)
{
    xOled.begin();
    xOled.setFont(u8g2_font_5x7_tf);
    xOled.clearBuffer();
    xOled.drawStr(0, 15, "KHOA CUA");
    xOled.drawStr(0, 31, "DANG KHOI");
    xOled.drawStr(0, 39, "DONG...");
    xOled.sendBuffer();
}

/**
  * @brief  Vẽ màn hình trạng thái, tối đa 1 lần mỗi OLED_PERIOD_MS.
  * @param  wifi: 1: có WiFi
  * @param  stm: 1: có kết nối với STM32
  * @param  cloud: trạng thái MQTT CLOUD_STATE_xxx
  * @param  epoch: giờ UTC, 0 nếu chưa có
  * @param  pending: số log chờ gửi
  * @param  pcIp: địa chỉ IP, chuỗi rỗng nếu không có WiFi.
  * @retval None
  */
void display_update(uint8_t wifi, uint8_t stm, uint8_t cloud, uint32_t epoch, uint16_t pending,
                    const char *pcIp)
{
    uint32_t ulNow = millis();
    uint32_t ulLocal;
    char cLine[16];

    if (ulNow - ulLastDraw < OLED_PERIOD_MS) {
        return;
    }
    ulLastDraw = ulNow;

    xOled.clearBuffer();

    xOled.drawStr(0, 7, wifi ? "WIFI : OK" : "WIFI : ...");
    xOled.drawStr(0, 15, stm ? "STM  : OK" : "STM  : --");
    xOled.drawStr(0, 23, (cloud == CLOUD_STATE_OK) ? "MQTT : OK" :
                         ((cloud == CLOUD_STATE_ERROR) ? "MQTT : LOI" : "MQTT : .."));

    snprintf(cLine, sizeof(cLine), "LOG CHO: %u", (unsigned)pending);
    xOled.drawStr(0, 31, cLine);

    /* Dòng cuối luân phiên mỗi 4 giây: địa chỉ IP / giờ và thời gian đã chạy */
    if (pcIp[0] != '\0' && ((ulNow / 4000UL) & 1UL) != 0UL) {
        snprintf(cLine, sizeof(cLine), "%s", pcIp);
    } else if (epoch != 0) {
        ulLocal = epoch + (uint32_t)OLED_TZ_OFFSET_S;
        snprintf(cLine, sizeof(cLine), "%02lu:%02lu %lus",
                 (unsigned long)((ulLocal / 3600UL) % 24UL),
                 (unsigned long)((ulLocal / 60UL) % 60UL),
                 (unsigned long)(ulNow / 1000UL));
    } else {
        snprintf(cLine, sizeof(cLine), "--:-- %lus", (unsigned long)(ulNow / 1000UL));
    }
    xOled.drawStr(0, 39, cLine);

    xOled.sendBuffer();
}

/**
  * @brief  Vẽ tiến độ nạp firmware, tối đa 5 lần mỗi giây.
  * @param  pcStage: tên bước đang làm
  * @param  ucPercent: phần trăm hoàn thành.
  * @retval None
  */
void display_ota(const char *pcStage, uint8_t ucPercent)
{
    uint32_t ulNow = millis();
    char cLine[16];

    if (ulNow - ulLastDraw < 200UL) {
        return;
    }
    ulLastDraw = ulNow;

    xOled.clearBuffer();
    xOled.drawStr(0, 7, "NAP STM32");
    xOled.drawStr(0, 17, pcStage);
    xOled.drawFrame(0, 22, 72, 8);
    xOled.drawBox(1, 23, (uint8_t)(70U * ucPercent / 100U), 6);
    snprintf(cLine, sizeof(cLine), "%u%%", (unsigned)ucPercent);
    xOled.drawStr(0, 39, cLine);
    xOled.sendBuffer();
}
