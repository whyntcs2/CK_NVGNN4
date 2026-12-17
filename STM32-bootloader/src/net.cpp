#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include "net.h"
#include "config.h"

static uint8_t ucLastWifi = 0xFF;
static uint8_t ucTimeShown = 0;

void net_init(void)
{
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
#if WIFI_LOW_TX_POWER
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
#endif
    configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);
    Serial.printf("[NET] Dang ket noi WiFi \"%s\"...\n", WIFI_SSID);
}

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

uint8_t net_wifi_ok(void)
{
    return (WiFi.status() == WL_CONNECTED) ? 1 : 0;
}

uint32_t net_epoch(void)
{
    time_t t = time(NULL);
    return (t >= (time_t)EPOCH_VALID_MIN) ? (uint32_t)t : 0;
}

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
