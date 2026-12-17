#include <Arduino.h>
#include "config.h"
#include "net.h"
#include "log_store.h"
#include "stm32_link.h"
#include "display.h"
#include "cloud.h"
#include "ota.h"
#include "stm32_boot.h"

static uint32_t ulLastStatus = 0;
static uint32_t ulLastTime   = 0;
static uint8_t  ucTimeSent   = 0;
static uint32_t ulLastBeat   = 0;
static CloudMsg   xMsg;

#define BEAT_PERIOD_MS  5000UL

void setup(void)
{
    boot_init();
    Serial.begin(115200);
    display_init();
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

    if (ota_uart_busy()) {
        ulLastStatus = ulNow;
    }

    if (ulNow - ulLastStatus >= STATUS_PERIOD_MS) {
        ulLastStatus = ulNow;
        link_send_status(net_wifi_ok(), (cloud_state() == CLOUD_STATE_OK) ? 1 : 0, log_store_count());
    }

    if (link_stm32_alive() && !ota_uart_busy()) {
        uint8_t i;

        if (link_take_need_users()) {
            cloud_resend_names();
            ucTimeSent = 0;
        }
        for (i = 0; i < 4U && cloud_take_name(&xMsg, link_stm32_boot()); i++) {
            link_forward(&xMsg);
            delay(5);
        }
    }

    while (cloud_take_cmd(&xMsg)) {
        if (link_stm32_alive() && !ota_uart_busy()) {
            link_forward(&xMsg);
            Serial.printf("[STM] Da chuyen lenh tu xa (%u byte ma hoa) xuong STM32\n", (unsigned)xMsg.len);
        } else {
            Serial.println("[STM] Bo lenh tu xa: STM32 chua san sang / dang nap firmware");
        }
    }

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

    if (ota_screen(cStage, sizeof(cStage), &ucPct)) {
        display_ota(cStage, ucPct);
    } else {
        net_ip(cIp, sizeof(cIp));
        display_update(net_wifi_ok(), link_stm32_alive(), cloud_state(), ulEpoch, log_store_count(), cIp);
    }

    delay(2);
}
