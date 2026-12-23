/**
  ******************************************************************************
  * @file    comm_key.h
  * @brief   Khóa AES, PIN admin và bố cục payload mã hóa.
  *          Chép comm_key.h.example thành comm_key.h rồi thay bằng khóa thật, không commit.
  *          Bố cục payload: header/IV (12 byte) | bản mã | tag (16 byte). Trong đó IV gồm:
  *            device ID (4) | boot ID (4) | bộ đếm (4)
  *          Ở chiều xuống, bộ đếm chỉ dùng 3 byte; byte 11 là ID người dùng hoặc 0xFE.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_KEY_H
#define COMM_KEY_H

/* Exported constants --------------------------------------------------------*/
/* Khóa chiều lên (STM32 -> Edge): log, kết quả lệnh, trạng thái */
#define COMM_AES_KEY        { 0x2A, 0xC6, 0x59, 0x66, 0x4F, 0x0F, 0x61, 0xB8, 0xAF, 0x19, 0xF9, 0x12, 0x17, 0x6F, 0xD2, 0x85 }
/* Khóa chiều xuống (Edge -> STM32): tên người dùng, lệnh từ xa */
#define COMM_AES_KEY_DOWN   { 0xB1, 0xBC, 0x73, 0x17, 0x24, 0x5A, 0xC6, 0xD8, 0x36, 0x39, 0xE4, 0x91, 0x4F, 0x4A, 0x05, 0x87 }

/* PIN admin, đúng 4 phím; không dùng C và D vì đó là phím xóa và phím menu */
#define CTRL_ADMIN_PIN      "*AB#"

#define COMM_SEAL_HDR       12U                             /*!< Độ dài header, cũng là IV */
#define COMM_SEAL_TAG       16U                             /*!< Độ dài tag xác thực */
#define COMM_SEAL_OVERHEAD  (COMM_SEAL_HDR + COMM_SEAL_TAG) /*!< Số byte tăng thêm khi mã hóa */
#define COMM_SEAL_CMD_INDEX 0xFEU                           /*!< Byte 11 của IV khi bản tin là lệnh từ xa */

#endif /* COMM_KEY_H */
