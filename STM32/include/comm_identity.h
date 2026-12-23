/**
  ******************************************************************************
  * @file    comm_identity.h
  * @brief   Khai báo hàm cấp boot ID, mỗi lần khởi động 1 số mới, lưu trong flash.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_IDENTITY_H
#define COMM_IDENTITY_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported functions --------------------------------------------------------*/
int CommIdentity_ReserveBoot(uint32_t *boot);
#endif /* COMM_IDENTITY_H */
