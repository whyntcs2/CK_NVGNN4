/**
  ******************************************************************************
  * @file    as608.h
  * @brief   Khai báo thư viện cảm biến vân tay AS608 (giao tiếp UART).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef AS608_H
#define AS608_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x.h"

/* Exported constants --------------------------------------------------------*/
#define AS608_LIB_SIZE   300U                             /*!< Số mẫu vân tay module lưu được */
#define AS608_IDX_PAGES  ((AS608_LIB_SIZE + 255U) / 256U) /*!< Số trang bảng chỉ mục, mỗi trang 256 ID */

/* Exported types and functions ----------------------------------------------*/
void as608_init(USART_TypeDef *usart);

/**
  * @brief  Kết quả lệnh GenImg (0x01): chụp ảnh vân tay vào ImageBuffer
  */
typedef enum {
    GenImg_OK        = 0x00, /*!< Chụp ảnh thành công */
    GenImg_PKT_ERR   = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    GenImg_NO_FINGER = 0x02, /*!< Không có ngón tay */
    GenImg_IMG_FAIL  = 0x03, /*!< Chụp ảnh thất bại */
    GenImg_COMM_ERR  = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} GenImg_Status;
GenImg_Status as608_GenImg(void);

/**
  * @brief  Kết quả lệnh Img2Tz (0x02): tạo đặc trưng từ ảnh vào CharBuffer
  */
typedef enum {
    Img2Tz_OK        = 0x00, /*!< Tạo đặc trưng thành công */
    Img2Tz_PKT_ERR   = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    Img2Tz_DISORDER  = 0x06, /*!< Ảnh quá lộn xộn */
    Img2Tz_FEW_POINT = 0x07, /*!< Quá ít điểm đặc trưng */
    Img2Tz_NO_IMAGE  = 0x15, /*!< Không có ảnh gốc hợp lệ */
    Img2Tz_COMM_ERR  = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} Img2Tz_Status;
Img2Tz_Status as608_Img2Tz(uint8_t buffer_id);

/**
  * @brief  Kết quả lệnh RegModel (0x05): ghép 2 CharBuffer thành 1 mẫu
  */
typedef enum {
    RegModel_OK       = 0x00, /*!< Ghép mẫu thành công */
    RegModel_PKT_ERR  = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    RegModel_Fail_CB  = 0x0A, /*!< 2 lần đặt không cùng 1 ngón */
    RegModel_COMM_ERR = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} RegModel_Status;
RegModel_Status as608_RegModel(void);

/**
  * @brief  Kết quả lệnh Store (0x06): lưu mẫu vào flash của module
  */
typedef enum {
    Store_OK        = 0x00, /*!< Lưu thành công */
    Store_PKT_ERR   = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    Store_BEYOND    = 0x0B, /*!< ID vượt quá dung lượng thư viện */
    Store_ERR_FLASH = 0x18, /*!< Module ghi flash bị lỗi */
    Store_COMM_ERR  = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} Store_Status;
Store_Status as608_Store(uint8_t buffer_id, uint16_t page_id);

/**
  * @brief  Kết quả lệnh Search (0x04): tìm vân tay trong thư viện
  */
typedef enum {
    Search_OK       = 0x00, /*!< Tìm thấy */
    Search_PKT_ERR  = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    Search_NO_MATCH = 0x09, /*!< Không có trong thư viện */
    Search_COMM_ERR = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} Search_Status;
Search_Status as608_Search(uint8_t buffer_id, uint16_t start_page, uint16_t page_num,
                           uint16_t *page_id, uint16_t *score);

/**
  * @brief  Kết quả lệnh DeletChar (0x0C): xóa mẫu
  */
typedef enum {
    Delete_OK       = 0x00, /*!< Xóa thành công */
    Delete_PKT_ERR  = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    Delete_FAIL     = 0x10, /*!< Xóa thất bại */
    Delete_COMM_ERR = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} Delete_Status;
Delete_Status as608_DeletChar(uint16_t page_id, uint16_t count);

/**
  * @brief  Kết quả lệnh ReadIndexTable (0x1F): đọc danh sách ID đã dùng
  */
typedef enum {
    IdxTbl_OK       = 0x00, /*!< Đọc thành công */
    IdxTbl_PKT_ERR  = 0x01, /*!< Module nhận gói lệnh bị lỗi */
    IdxTbl_COMM_ERR = 0xFF  /*!< Lỗi giao tiếp giữa MCU và AS608 */
} IdxTbl_Status;
IdxTbl_Status as608_ReadIndexTable(uint8_t page, uint8_t *table);

uint8_t  idx_is_used(const uint8_t *table, uint8_t pos);
uint16_t idx_count(const uint8_t *table);

/**
  * @brief  Kết quả nhận diện 1 lần (chụp, tạo đặc trưng, tìm)
  */
typedef enum {
    ID_OK = 0,    /*!< Nhận ra vân tay */
    ID_NO_FINGER, /*!< Không có ngón tay */
    ID_BAD_IMAGE, /*!< Ảnh xấu, cần đặt lại tay */
    ID_NOT_FOUND, /*!< Vân tay không có trong thư viện */
    ID_COMM_ERR   /*!< Lỗi giao tiếp */
} Identify_Status;
Identify_Status as608_identify(uint16_t *id, uint16_t *score);

/**
  * @brief  Kết quả tìm ID còn trống
  */
typedef enum {
    FREE_OK = 0,  /*!< Tìm được ID trống */
    FREE_FULL,    /*!< Thư viện đã đầy */
    FREE_COMM_ERR /*!< Đọc bảng chỉ mục bị lỗi */
} FreeId_Status;
FreeId_Status as608_find_free_id(uint16_t *free_id);

/**
  * @brief  Kết quả đăng ký vân tay
  */
typedef enum {
    ENROLL_OK = 0,     /*!< Đăng ký thành công */
    ENROLL_TIMEOUT,    /*!< Hết giờ chờ đặt hoặc nhấc tay */
    ENROLL_BAD_IMAGE,  /*!< Ảnh xấu */
    ENROLL_MISMATCH,   /*!< 2 lần đặt không cùng 1 ngón */
    ENROLL_ID_INVALID, /*!< ID vượt quá dung lượng */
    ENROLL_FLASH_ERR,  /*!< Module ghi flash bị lỗi */
    ENROLL_COMM_ERR,   /*!< Lỗi giao tiếp */
    ENROLL_LIB_FULL    /*!< Thư viện đã đầy */
} Enroll_Status;

Enroll_Status as608_enroll_save(uint16_t page_id);

#endif /* AS608_H */
