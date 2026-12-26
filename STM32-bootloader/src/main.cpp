/**
  ******************************************************************************
  * @file    main.cpp
  * @brief   Chương trình chính của ESP32-C3: cầu nối giữa STM32 (UART) và MQTT (WiFi),
  *          kèm trang web nạp firmware cho STM32.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include "config.h"
#include "net.h"
#include "log_store.h"
#include "stm32_link.h"
#include "display.h"
#include "cloud.h"
#include "ota.h"
#include "stm32_boot.h"

/* Private variables ---------------------------------------------------------*/
static uint32_t ulLastStatus = 0; /*!< Lần gửi trạng thái gần nhất */
static uint32_t ulLastTime   = 0; /*!< Lần gửi giờ gần nhất */
static uint8_t  ucTimeSent   = 0; /*!< 0: phải gửi giờ ngay */
static uint32_t ulLastBeat   = 0; /*!< Lần in trạng thái ra Serial gần nhất */
static CloudMsg   xMsg;           /*!< Bản tin đang chuyển tiếp */

/* Private define ------------------------------------------------------------*/
#define BEAT_PERIOD_MS  5000UL /*!< Chu kỳ in trạng thái ra Serial */

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo hệ thống, chạy 1 lần sau khi bật nguồn.
  * @param  None
  * @retval None
  */
void setup(void)
{
    boot_init(); /* Phải gọi đầu tiên để BOOT0 = 0 và nhả chân reset của STM32 */
    Serial.begin(115200);
    /* Mặc định mỗi lệnh in treo tới 2 giây nếu cắm USB mà không mở Serial Monitor, làm hỏng MQTT */
    Serial.setTxTimeoutMs(1);
    display_init();
    /* Chờ cổng USB tối đa 3 giây, không cắm máy tính vẫn chạy tiếp */
    while (!Serial && millis() < 3000UL) {
        delay(10);
    }
    delay(200);
    Serial.println("\n=== ESP32-C3 khoa cua - buoc 9c-3 ===");

    if (!log_store_init()) {
        Serial.println("[ESP] CANH BAO: hang doi log LittleFS loi, tiep tuc chay khong luu log");
    }
    net_init();
    link_init();
    cloud_init();
    ota_init();
}

/**
  * @brief  Vòng lặp chính: chuyển tiếp dữ liệu, gửi trạng thái và vẽ màn hình.
  * @param  None
  * @retval None
  */
void loop(void)
{
    uint32_t ulNow = millis();
    uint32_t ulEpoch;
    char     cIp[16];
    char     cStage[24];
    uint8_t  ucPct;

    net_poll();
    ota_poll();
    link_poll();

    /* Đang nạp firmware: UART dành cho bootloader, không gửi khung nào */
    if (ota_uart_busy()) {
        ulLastStatus = ulNow;
    }

    if (ulNow - ulLastStatus >= STATUS_PERIOD_MS) {
        ulLastStatus = ulNow;
        link_send_status(net_wifi_ok(), (cloud_state() == CLOUD_STATE_OK) ? 1 : 0, log_store_count());
    }

    /* Gửi tên cho STM32, tối đa 4 tên mỗi vòng để không làm đầy bộ đệm nhận */
    if (link_stm32_alive() && !ota_uart_busy()) {
        uint8_t i;

        /* STM32 vừa kết nối hoặc khởi động lại: gửi lại toàn bộ tên và giờ */
        if (link_take_need_users()) {
            cloud_resend_names();
            ucTimeSent = 0;
        }
        for (i = 0; i < 4U && cloud_take_name(&xMsg, link_stm32_boot()); i++) {
            link_forward(&xMsg);
            delay(5);
        }
    }

    /* Lệnh từ xa chỉ có giá trị tức thời: STM32 chưa sẵn sàng thì bỏ, không giữ lại */
    while (cloud_take_cmd(&xMsg)) {
        if (link_stm32_alive() && !ota_uart_busy()) {
            link_forward(&xMsg);
            Serial.printf("[STM] Da chuyen lenh tu xa (%u byte ma hoa) xuong STM32\n", (unsigned)xMsg.len);
        } else {
            Serial.println("[STM] Bo lenh tu xa: STM32 chua san sang / dang nap firmware");
        }
    }

    /* Gửi giờ UTC cho STM32 */
    ulEpoch = net_epoch();
    if (ulEpoch != 0 && !ota_uart_busy() && (!ucTimeSent || ulNow - ulLastTime >= TIME_PERIOD_MS)) {
        ulLastTime = ulNow;
        ucTimeSent = 1;
        link_send_time(ulEpoch);
    }

    if (ulNow - ulLastBeat >= BEAT_PERIOD_MS) {
        ulLastBeat = ulNow;
        Serial.printf("[ESP] chay %lus | WiFi %s | MQTT %s | STM32 %s | gio %s | log cho %u | UART nhan %lu byte, %lu khung\n",
                      (unsigned long)(ulNow / 1000UL),
                      net_wifi_ok() ? "OK" : "chua",
                      (cloud_state() == CLOUD_STATE_OK) ? "OK" : ((cloud_state() == CLOUD_STATE_ERROR) ? "LOI" : ".."),
                      link_stm32_alive() ? "OK" : "chua thay",
                      (ulEpoch != 0) ? "OK" : "chua",
                      (unsigned)log_store_count(),
                      (unsigned long)link_rx_bytes(),
                      (unsigned long)link_rx_frames());
    }

    /* Đang có phiên nạp thì hiện tiến độ, không thì hiện màn hình trạng thái */
    if (ota_screen(cStage, sizeof(cStage), &ucPct)) {
        display_ota(cStage, ucPct);
    } else {
        net_ip(cIp, sizeof(cIp));
        display_update(net_wifi_ok(), link_stm32_alive(), cloud_state(), ulEpoch, log_store_count(), cIp);
    }

    delay(2);
}
