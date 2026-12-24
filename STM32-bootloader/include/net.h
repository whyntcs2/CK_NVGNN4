/**
  ******************************************************************************
  * @file    net.h
  * @brief   Khai báo phần WiFi và đồng bộ giờ NTP.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef NET_H
#define NET_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include <stddef.h>

/* Exported functions --------------------------------------------------------*/
void     net_init(void);
void     net_time_start(void);
void     net_poll(void);
uint8_t  net_wifi_ok(void);
uint32_t net_epoch(void);
void     net_ip(char *pcOut, size_t uxCap);

#endif /* NET_H */
