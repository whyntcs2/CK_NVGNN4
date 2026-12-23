/**
  ******************************************************************************
  * @file    comm_bench.h
  * @brief   Khai báo phép đo kích thước và thời gian đóng gói 1 sự kiện:
  *          Protobuf, JSON và Protobuf + AES-GCM. Chỉ có khi build với -DCOMM_BENCH.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_BENCH_H
#define COMM_BENCH_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define COMM_BENCH_RUNS  20U /*!< Số lần đo, lấy giá trị nhỏ nhất */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Kết quả đo. Thời gian có đơn vị 0,1 us; kích thước 0 là đóng gói lỗi
  */
typedef struct {
    uint16_t usPbBytes;   /*!< Số byte của bản Protobuf */
    uint16_t usJsonBytes; /*!< Số byte của bản JSON */
    uint16_t usPbUs10;    /*!< Thời gian đóng gói Protobuf */
    uint16_t usJsonUs10;  /*!< Thời gian đóng gói JSON */
    uint16_t usSealBytes; /*!< Số byte của Protobuf + AES-GCM */
    uint16_t usSealUs10;  /*!< Thời gian đóng gói Protobuf + AES-GCM */
} CommBench;

/* Exported functions --------------------------------------------------------*/
void CommBench_Run(CommBench *pxOut);

#endif /* COMM_BENCH_H */
