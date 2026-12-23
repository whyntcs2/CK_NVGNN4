/**
  ******************************************************************************
  * @file    stm32_link.h
  * @brief   Khai báo phần giao tiếp UART với STM32 khi chạy bình thường.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef STM32_LINK_H
#define STM32_LINK_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include "cloud.h"

/* Exported functions --------------------------------------------------------*/
void     link_init(void);
void     link_poll(void);
uint8_t  link_stm32_alive(void);
uint32_t link_rx_bytes(void);
uint32_t link_rx_frames(void);
void     link_send_status(uint8_t wifi, uint8_t cloud, uint16_t pending);
void     link_send_time(uint32_t epoch);
void     link_forward(const CloudMsg *pxMsg);
uint8_t  link_take_need_users(void);

void     link_suspend(void);
void     link_resume(void);
uint32_t link_stm32_version(void);
uint32_t link_stm32_boot(void);
uint16_t link_send_ota_prepare(uint32_t ulSize, uint32_t ulCrc);
void     link_send_ota_abort(uint16_t usSeq);
int      link_take_ota_reply(uint8_t *pucType, uint16_t *pusSeq);

#endif /* STM32_LINK_H */
