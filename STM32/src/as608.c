/**
  ******************************************************************************
  * @file    as608.c
  * @brief   Thư viện cảm biến vân tay AS608: đóng gói lệnh, nhận trả lời qua UART.
  *          Bố cục gói: EF 01 | địa chỉ (4) | loại gói (1) | độ dài (2) | nội dung | checksum (2)
  *          Các số nhiều byte theo thứ tự big-endian.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "as608.h"
#include "uart.h"

/* Private define ------------------------------------------------------------*/
#define AS608_ADDRESS      0xFFFFFFFFUL /*!< Địa chỉ mặc định của module */
#define AS608_BUFFER_SIZE  48U          /*!< Gói trả lời dài nhất là 44 byte (ReadIndexTable) */

/* Private typedef -----------------------------------------------------------*/
/**
  * @brief  Kết quả nhận gói trả lời
  */
typedef enum {
    AS608_OK = 0,      /*!< Gói hợp lệ */
    AS608_ERR_TIMEOUT, /*!< Hết giờ chờ byte */
    AS608_ERR_LENGTH,  /*!< Độ dài không hợp lý */
    AS608_ERR_HEADER,  /*!< Sai header hoặc sai địa chỉ */
    AS608_ERR_PID,     /*!< Không phải gói trả lời */
    AS608_ERR_CHECKSUM /*!< Sai checksum */
} AS608_Status;

/* Private variables ---------------------------------------------------------*/
static USART_TypeDef *as608_uart = AS608_UART;

/* Private function prototypes -----------------------------------------------*/
static void         as608_send_cmd(uint8_t cmd, const uint8_t *params, uint16_t param_len);
static AS608_Status as608_recv_ack(uint8_t *rx, uint16_t *rx_len);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Chọn cổng UART của AS608 và bật nhận dữ liệu bằng ngắt.
  * @note   Phải gọi trong task AS608, sau uart_cfg(), vì task gọi hàm này là task
  *   được đánh thức khi có byte.
  * @param  usart: cổng UART nối với AS608.
  * @retval None
  */
void as608_init(USART_TypeDef *usart)
{
    as608_uart = usart;
    uart_rx_start();
    uart_flush_rx();
}

/**
  * @brief  Gửi 1 gói lệnh đến AS608.
  * @param  cmd: mã lệnh
  * @param  params: tham số của lệnh, 0 nếu không có
  * @param  param_len: số byte tham số, tối đa 20.
  * @retval None
  */
static void as608_send_cmd(uint8_t cmd, const uint8_t *params, uint16_t param_len)
{
    uint8_t  buffer[32];
    uint16_t idx = 0;
    uint16_t i;
    uint16_t length = (uint16_t)(param_len + 3U);
    uint16_t sum = 0;

    if (param_len > (32U - 12U)) {
        return;
    }

    buffer[idx++] = 0xEF; /* Header */
    buffer[idx++] = 0x01;

    buffer[idx++] = (uint8_t)(AS608_ADDRESS >> 24); /* Địa chỉ module */
    buffer[idx++] = (uint8_t)(AS608_ADDRESS >> 16);
    buffer[idx++] = (uint8_t)(AS608_ADDRESS >> 8);
    buffer[idx++] = (uint8_t)(AS608_ADDRESS);

    buffer[idx++] = 0x01; /* Loại gói: 0x01 là gói lệnh */

    /* Độ dài = mã lệnh (1) + tham số + checksum (2) */
    buffer[idx++] = (uint8_t)(length >> 8);
    buffer[idx++] = (uint8_t)(length);

    buffer[idx++] = cmd;

    for (i = 0; i < param_len; i++) {
        buffer[idx++] = params[i];
    }

    /* Checksum cộng từ loại gói đến hết tham số */
    for (i = 6; i < idx; i++) {
        sum += buffer[i];
    }
    buffer[idx++] = (uint8_t)(sum >> 8);
    buffer[idx++] = (uint8_t)(sum);

    /* Bỏ byte thừa của lần trước để không lẫn vào trả lời của lệnh này */
    uart_flush_rx();
    for (i = 0; i < idx; i++) {
        uart_send_byte(as608_uart, buffer[i]);
    }
}

/**
  * @brief  Nhận và kiểm tra 1 gói trả lời của AS608.
  * @param  rx: bộ đệm nhận, tối thiểu AS608_BUFFER_SIZE byte
  * @param  rx_len: số byte đã nhận được.
  * @retval AS608_OK nếu gói hợp lệ, mã lỗi AS608_ERR_xxx nếu không.
  */
static AS608_Status as608_recv_ack(uint8_t *rx, uint16_t *rx_len)
{
    uint16_t i;
    uint32_t t;
    uint16_t len;
    uint16_t total;
    uint16_t sum = 0;
    uint16_t recv_sum;

    *rx_len = 0;

    /* Đợt 1: nhận 9 byte đầu để biết độ dài gói */
    for (i = 0; i < 9U; i++) {
        t = (i == 0U) ? 1000U : 50U; /* Byte đầu chờ lâu vì module cần thời gian xử lý */
        if (uart_recv_byte(&rx[i], t) != UART_OKE) {
            return AS608_ERR_TIMEOUT;
        }
        (*rx_len)++;
    }

    /* Kiểm tra header, địa chỉ và loại gói (0x07 là gói trả lời) */
    if (rx[0] != 0xEF || rx[1] != 0x01) {
        return AS608_ERR_HEADER;
    }

    if (rx[2] != (uint8_t)(AS608_ADDRESS >> 24) ||
        rx[3] != (uint8_t)(AS608_ADDRESS >> 16) ||
        rx[4] != (uint8_t)(AS608_ADDRESS >> 8)  ||
        rx[5] != (uint8_t)(AS608_ADDRESS)) {
        return AS608_ERR_HEADER;
    }

    if (rx[6] != 0x07) {
        return AS608_ERR_PID;
    }

    /* Kiểm tra độ dài trước khi nhận tiếp để không ghi tràn bộ đệm */
    len = (uint16_t)(((uint16_t)rx[7] << 8) | rx[8]);
    if (len < 3U || (9U + len) > AS608_BUFFER_SIZE) {
        return AS608_ERR_LENGTH;
    }

    /* Đợt 2: nhận phần nội dung và checksum */
    for (i = 9; i < (uint16_t)(9U + len); i++) {
        if (uart_recv_byte(&rx[i], 50U) != UART_OKE) {
            return AS608_ERR_TIMEOUT;
        }
        (*rx_len)++;
    }
    total = (uint16_t)(9U + len);

    /* Tính lại checksum và so với 2 byte cuối gói */
    for (i = 6; i < (uint16_t)(total - 2U); i++) {
        sum += rx[i];
    }
    recv_sum = (uint16_t)(((uint16_t)rx[total - 2U] << 8) | rx[total - 1U]);

    if (sum != recv_sum) {
        return AS608_ERR_CHECKSUM;
    }
    return AS608_OK;
}

/**
  * @brief  Chụp ảnh vân tay vào ImageBuffer (lệnh 0x01).
  * @param  None
  * @retval Mã xác nhận của module, GenImg_COMM_ERR nếu lỗi giao tiếp.
  */
GenImg_Status as608_GenImg(void)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;

    as608_send_cmd(0x01, 0, 0);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return GenImg_COMM_ERR;
    }
    return (GenImg_Status)rx[9];
}

/**
  * @brief  Tạo đặc trưng từ ảnh và lưu vào CharBuffer (lệnh 0x02).
  * @param  buffer_id: 1: CharBuffer1, 2: CharBuffer2.
  * @retval Mã xác nhận của module, Img2Tz_COMM_ERR nếu lỗi giao tiếp.
  */
Img2Tz_Status as608_Img2Tz(uint8_t buffer_id)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;
    uint8_t  p[1];

    p[0] = buffer_id;
    as608_send_cmd(0x02, p, 1);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return Img2Tz_COMM_ERR;
    }
    return (Img2Tz_Status)rx[9];
}

/**
  * @brief  Ghép CharBuffer1 và CharBuffer2 thành 1 mẫu (lệnh 0x05).
  * @param  None
  * @retval Mã xác nhận của module, RegModel_COMM_ERR nếu lỗi giao tiếp.
  */
RegModel_Status as608_RegModel(void)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;

    as608_send_cmd(0x05, 0, 0);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return RegModel_COMM_ERR;
    }
    return (RegModel_Status)rx[9];
}

/**
  * @brief  Lưu mẫu từ CharBuffer vào flash của module (lệnh 0x06).
  * @param  buffer_id: CharBuffer chứa mẫu: 1 hoặc 2
  * @param  page_id: ID sẽ lưu mẫu.
  * @retval Mã xác nhận của module, Store_COMM_ERR nếu lỗi giao tiếp.
  */
Store_Status as608_Store(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;
    uint8_t  p[3];

    p[0] = buffer_id;
    p[1] = (uint8_t)(page_id >> 8);
    p[2] = (uint8_t)(page_id);

    as608_send_cmd(0x06, p, 3);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return Store_COMM_ERR;
    }
    return (Store_Status)rx[9];
}

/**
  * @brief  Tìm vân tay trong CharBuffer trên một dải ID (lệnh 0x04).
  * @param  buffer_id: CharBuffer chứa đặc trưng cần tìm: 1 hoặc 2
  * @param  start_page: ID bắt đầu tìm
  * @param  page_num: số ID cần tìm
  * @param  page_id: ID tìm thấy, chỉ hợp lệ khi trả về Search_OK
  * @param  score: điểm giống nhau, chỉ hợp lệ khi trả về Search_OK.
  * @retval Mã xác nhận của module, Search_COMM_ERR nếu lỗi giao tiếp.
  */
Search_Status as608_Search(uint8_t buffer_id, uint16_t start_page, uint16_t page_num,
                           uint16_t *page_id, uint16_t *score)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;
    uint8_t  p[5];

    p[0] = buffer_id;
    p[1] = (uint8_t)(start_page >> 8);
    p[2] = (uint8_t)(start_page);
    p[3] = (uint8_t)(page_num >> 8);
    p[4] = (uint8_t)(page_num);

    as608_send_cmd(0x04, p, 5);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return Search_COMM_ERR;
    }

    if (rx[9] == Search_OK) {
        /* Gói báo tìm thấy phải đủ 16 byte mới có ID và điểm */
        if (n < 16U) {
            return Search_COMM_ERR;
        }
        *page_id = (uint16_t)(((uint16_t)rx[10] << 8) | rx[11]);
        *score   = (uint16_t)(((uint16_t)rx[12] << 8) | rx[13]);
    }
    return (Search_Status)rx[9];
}

/**
  * @brief  Xóa một số mẫu liên tiếp trong thư viện (lệnh 0x0C).
  * @param  page_id: ID bắt đầu xóa
  * @param  count: số mẫu cần xóa.
  * @retval Mã xác nhận của module, Delete_COMM_ERR nếu lỗi giao tiếp.
  */
Delete_Status as608_DeletChar(uint16_t page_id, uint16_t count)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;
    uint8_t  p[4];

    p[0] = (uint8_t)(page_id >> 8);
    p[1] = (uint8_t)(page_id);
    p[2] = (uint8_t)(count >> 8);
    p[3] = (uint8_t)(count);

    as608_send_cmd(0x0C, p, 4);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return Delete_COMM_ERR;
    }
    return (Delete_Status)rx[9];
}

/**
  * @brief  Đọc 1 trang bảng chỉ mục (lệnh 0x1F).
  * @note   Mỗi trang 32 byte = 256 ID, bit bằng 1 là ID đã có mẫu.
  *   ID = trang * 256 + byte * 8 + bit.
  * @param  page: trang cần đọc: 0 là ID 0..255, 1 là ID 256..511
  * @param  table: mảng 32 byte nhận kết quả.
  * @retval Mã xác nhận của module, IdxTbl_COMM_ERR nếu lỗi giao tiếp.
  */
IdxTbl_Status as608_ReadIndexTable(uint8_t page, uint8_t *table)
{
    uint8_t  rx[AS608_BUFFER_SIZE];
    uint16_t n;
    uint8_t  p[1];
    uint8_t  i;

    p[0] = page;
    as608_send_cmd(0x1F, p, 1);
    if (as608_recv_ack(rx, &n) != AS608_OK) {
        return IdxTbl_COMM_ERR;
    }

    if (rx[9] != IdxTbl_OK) {
        return (IdxTbl_Status)rx[9];
    }

    /* Trả lời đúng phải dài 44 byte = 9 đầu gói + 1 mã xác nhận + 32 + 2 checksum */
    if (n != 44U) {
        return IdxTbl_COMM_ERR;
    }

    for (i = 0; i < 32U; i++) {
        table[i] = rx[10U + i];
    }
    return IdxTbl_OK;
}

/**
  * @brief  Kiểm tra 1 vị trí trong trang chỉ mục đã có mẫu hay chưa.
  * @param  table: trang chỉ mục 32 byte đã đọc về
  * @param  pos: vị trí trong trang, từ 0 đến 255.
  * @retval 1 nếu đã có mẫu, 0 nếu còn trống.
  */
uint8_t idx_is_used(const uint8_t *table, uint8_t pos)
{
    uint8_t byte_idx = (uint8_t)(pos >> 3);
    uint8_t bit_idx  = (uint8_t)(pos & 7U);

    return (uint8_t)((table[byte_idx] >> bit_idx) & 1U);
}

/**
  * @brief  Đếm số mẫu trong 1 trang chỉ mục.
  * @param  table: trang chỉ mục 32 byte đã đọc về.
  * @retval Số mẫu có trong trang.
  */
uint16_t idx_count(const uint8_t *table)
{
    uint16_t count = 0;
    uint8_t  i, b;

    for (i = 0; i < 32U; i++) {
        b = table[i];
        while (b != 0U) {
            b &= (uint8_t)(b - 1U); /* Xóa bit 1 thấp nhất */
            count++;
        }
    }
    return count;
}

/**
  * @brief  Nhận diện vân tay 1 lần, không chờ người dùng đặt tay.
  * @param  id: ID nhận ra, chỉ hợp lệ khi trả về ID_OK
  * @param  score: điểm giống nhau, chỉ hợp lệ khi trả về ID_OK.
  * @retval Kết quả nhận diện Identify_Status.
  */
Identify_Status as608_identify(uint16_t *id, uint16_t *score)
{
    GenImg_Status g;
    Img2Tz_Status t;
    Search_Status s;

    /* Bước 1: chụp ảnh */
    g = as608_GenImg();
    if (g == GenImg_NO_FINGER) return ID_NO_FINGER;
    if (g != GenImg_OK) {
        return (g == GenImg_IMG_FAIL) ? ID_BAD_IMAGE : ID_COMM_ERR;
    }

    /* Bước 2: tạo đặc trưng vào CharBuffer1 */
    t = as608_Img2Tz(1);
    if (t != Img2Tz_OK) {
        return (t == Img2Tz_COMM_ERR || t == Img2Tz_PKT_ERR) ? ID_COMM_ERR : ID_BAD_IMAGE;
    }

    /* Bước 3: tìm trong toàn bộ thư viện */
    s = as608_Search(1, 0, AS608_LIB_SIZE, id, score);
    if (s == Search_OK)       return ID_OK;
    if (s == Search_NO_MATCH) return ID_NOT_FOUND;
    return ID_COMM_ERR;
}

/**
  * @brief  Tìm ID trống đầu tiên trong thư viện.
  * @param  free_id: ID trống, chỉ hợp lệ khi trả về FREE_OK.
  * @retval Kết quả tìm FreeId_Status.
  */
FreeId_Status as608_find_free_id(uint16_t *free_id)
{
    uint8_t  tbl[32];
    uint8_t  page;
    uint16_t pos;
    uint16_t id;

    for (page = 0; page < AS608_IDX_PAGES; page++) {
        if (as608_ReadIndexTable(page, tbl) != IdxTbl_OK) {
            return FREE_COMM_ERR;
        }

        for (pos = 0; pos < 256U; pos++) {
            id = (uint16_t)(page * 256U + pos);

            if (id >= AS608_LIB_SIZE) { /* Đã xét hết các ID của module */
                return FREE_FULL;
            }
            if (idx_is_used(tbl, (uint8_t)pos) == 0U) {
                *free_id = id;
                return FREE_OK;
            }
        }
    }
    return FREE_FULL;
}

/**
  * @brief  Bước cuối của đăng ký: ghép 2 lần đặt tay thành mẫu rồi lưu.
  * @note   Trước đó phải tạo xong đặc trưng ở CharBuffer1 và CharBuffer2.
  * @param  page_id: ID sẽ lưu mẫu.
  * @retval Kết quả đăng ký Enroll_Status.
  */
Enroll_Status as608_enroll_save(uint16_t page_id)
{
    RegModel_Status r;
    Store_Status    s;

    r = as608_RegModel();
    if (r == RegModel_Fail_CB) return ENROLL_MISMATCH;
    if (r != RegModel_OK)      return ENROLL_COMM_ERR;

    s = as608_Store(1, page_id);
    if (s == Store_OK)        return ENROLL_OK;
    if (s == Store_BEYOND)    return ENROLL_ID_INVALID;
    if (s == Store_ERR_FLASH) return ENROLL_FLASH_ERR;
    return ENROLL_COMM_ERR;
}
