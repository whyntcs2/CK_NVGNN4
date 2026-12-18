#ifndef AS608_H
#define AS608_H

#include "stm32f10x.h"

#define AS608_LIB_SIZE   300U
#define AS608_IDX_PAGES  ((AS608_LIB_SIZE + 255U) / 256U)

void as608_init(USART_TypeDef *usart);

typedef enum {
    GenImg_OK        = 0x00,
    GenImg_PKT_ERR   = 0x01,
    GenImg_NO_FINGER = 0x02,
    GenImg_IMG_FAIL  = 0x03,
    GenImg_COMM_ERR  = 0xFF
} GenImg_Status;
GenImg_Status as608_GenImg(void);

typedef enum {
    Img2Tz_OK        = 0x00,
    Img2Tz_PKT_ERR   = 0x01,
    Img2Tz_DISORDER  = 0x06,
    Img2Tz_FEW_POINT = 0x07,
    Img2Tz_NO_IMAGE  = 0x15,
    Img2Tz_COMM_ERR  = 0xFF
} Img2Tz_Status;
Img2Tz_Status as608_Img2Tz(uint8_t buffer_id);

typedef enum {
    RegModel_OK       = 0x00,
    RegModel_PKT_ERR  = 0x01,
    RegModel_Fail_CB  = 0x0A,
    RegModel_COMM_ERR = 0xFF
} RegModel_Status;
RegModel_Status as608_RegModel(void);

typedef enum {
    Store_OK        = 0x00,
    Store_PKT_ERR   = 0x01,
    Store_BEYOND    = 0x0B,
    Store_ERR_FLASH = 0x18,
    Store_COMM_ERR  = 0xFF
} Store_Status;
Store_Status as608_Store(uint8_t buffer_id, uint16_t page_id);

typedef enum {
    Search_OK       = 0x00,
    Search_PKT_ERR  = 0x01,
    Search_NO_MATCH = 0x09,
    Search_COMM_ERR = 0xFF
} Search_Status;
Search_Status as608_Search(uint8_t buffer_id, uint16_t start_page, uint16_t page_num,
                           uint16_t *page_id, uint16_t *score);

typedef enum {
    Delete_OK       = 0x00,
    Delete_PKT_ERR  = 0x01,
    Delete_FAIL     = 0x10,
    Delete_COMM_ERR = 0xFF
} Delete_Status;
Delete_Status as608_DeletChar(uint16_t page_id, uint16_t count);

typedef enum {
    IdxTbl_OK       = 0x00,
    IdxTbl_PKT_ERR  = 0x01,
    IdxTbl_COMM_ERR = 0xFF
} IdxTbl_Status;
IdxTbl_Status as608_ReadIndexTable(uint8_t page, uint8_t *table);

uint8_t  idx_is_used(const uint8_t *table, uint8_t pos);
uint16_t idx_count(const uint8_t *table);

typedef enum {
    ID_OK = 0,
    ID_NO_FINGER,
    ID_BAD_IMAGE,
    ID_NOT_FOUND,
    ID_COMM_ERR
} Identify_Status;
Identify_Status as608_identify(uint16_t *id, uint16_t *score);

typedef enum {
    FREE_OK = 0,
    FREE_FULL,
    FREE_COMM_ERR
} FreeId_Status;
FreeId_Status as608_find_free_id(uint16_t *free_id);

typedef enum {
    ENROLL_OK = 0,
    ENROLL_TIMEOUT,
    ENROLL_BAD_IMAGE,
    ENROLL_MISMATCH,
    ENROLL_ID_INVALID,
    ENROLL_FLASH_ERR,
    ENROLL_COMM_ERR,
    ENROLL_LIB_FULL
} Enroll_Status;

Enroll_Status as608_enroll_save(uint16_t page_id);

#endif