#include "as608.h"
#include "uart.h"

#define AS608_ADDRESS      0xFFFFFFFFUL
#define AS608_BUFFER_SIZE  48U

typedef enum {
    AS608_OK = 0,
    AS608_ERR_TIMEOUT,
    AS608_ERR_LENGTH,
    AS608_ERR_HEADER,
    AS608_ERR_PID,
    AS608_ERR_CHECKSUM
} AS608_Status;

static USART_TypeDef *as608_uart = AS608_UART;

static void         as608_send_cmd(uint8_t cmd, const uint8_t *params, uint16_t param_len);
static AS608_Status as608_recv_ack(uint8_t *rx, uint16_t *rx_len);

void as608_init(USART_TypeDef *usart)
{
    as608_uart = usart;
    uart_rx_start();
    uart_flush_rx();
}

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

    buffer[idx++] = 0xEF;
    buffer[idx++] = 0x01;

    buffer[idx++] = (uint8_t)(AS608_ADDRESS >> 24);
    buffer[idx++] = (uint8_t)(AS608_ADDRESS >> 16);
    buffer[idx++] = (uint8_t)(AS608_ADDRESS >> 8);
    buffer[idx++] = (uint8_t)(AS608_ADDRESS);

    buffer[idx++] = 0x01;

    buffer[idx++] = (uint8_t)(length >> 8);
    buffer[idx++] = (uint8_t)(length);

    buffer[idx++] = cmd;

    for (i = 0; i < param_len; i++) {
        buffer[idx++] = params[i];
    }

    for (i = 6; i < idx; i++) {
        sum += buffer[i];
    }
    buffer[idx++] = (uint8_t)(sum >> 8);
    buffer[idx++] = (uint8_t)(sum);

    uart_flush_rx();
    for (i = 0; i < idx; i++) {
        uart_send_byte(as608_uart, buffer[i]);
    }
}

static AS608_Status as608_recv_ack(uint8_t *rx, uint16_t *rx_len)
{
    uint16_t i;
    uint32_t t;
    uint16_t len;
    uint16_t total;
    uint16_t sum = 0;
    uint16_t recv_sum;

    *rx_len = 0;

    for (i = 0; i < 9U; i++) {
        t = (i == 0U) ? 1000U : 50U;
        if (uart_recv_byte(&rx[i], t) != UART_OKE) {
            return AS608_ERR_TIMEOUT;
        }
        (*rx_len)++;
    }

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

    len = (uint16_t)(((uint16_t)rx[7] << 8) | rx[8]);
    if (len < 3U || (9U + len) > AS608_BUFFER_SIZE) {
        return AS608_ERR_LENGTH;
    }

    for (i = 9; i < (uint16_t)(9U + len); i++) {
        if (uart_recv_byte(&rx[i], 50U) != UART_OKE) {
            return AS608_ERR_TIMEOUT;
        }
        (*rx_len)++;
    }
    total = (uint16_t)(9U + len);

    for (i = 6; i < (uint16_t)(total - 2U); i++) {
        sum += rx[i];
    }
    recv_sum = (uint16_t)(((uint16_t)rx[total - 2U] << 8) | rx[total - 1U]);

    if (sum != recv_sum) {
        return AS608_ERR_CHECKSUM;
    }
    return AS608_OK;
}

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
        if (n < 16U) {
            return Search_COMM_ERR;
        }
        *page_id = (uint16_t)(((uint16_t)rx[10] << 8) | rx[11]);
        *score   = (uint16_t)(((uint16_t)rx[12] << 8) | rx[13]);
    }
    return (Search_Status)rx[9];
}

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

    if (n != 44U) {
        return IdxTbl_COMM_ERR;
    }

    for (i = 0; i < 32U; i++) {
        table[i] = rx[10U + i];
    }
    return IdxTbl_OK;
}

uint8_t idx_is_used(const uint8_t *table, uint8_t pos)
{
    uint8_t byte_idx = (uint8_t)(pos >> 3);
    uint8_t bit_idx  = (uint8_t)(pos & 7U);

    return (uint8_t)((table[byte_idx] >> bit_idx) & 1U);
}

uint16_t idx_count(const uint8_t *table)
{
    uint16_t count = 0;
    uint8_t  i, b;

    for (i = 0; i < 32U; i++) {
        b = table[i];
        while (b != 0U) {
            b &= (uint8_t)(b - 1U);
            count++;
        }
    }
    return count;
}

Identify_Status as608_identify(uint16_t *id, uint16_t *score)
{
    GenImg_Status g;
    Img2Tz_Status t;
    Search_Status s;

    g = as608_GenImg();
    if (g == GenImg_NO_FINGER) return ID_NO_FINGER;
    if (g != GenImg_OK) {
        return (g == GenImg_IMG_FAIL) ? ID_BAD_IMAGE : ID_COMM_ERR;
    }

    t = as608_Img2Tz(1);
    if (t != Img2Tz_OK) {
        return (t == Img2Tz_COMM_ERR || t == Img2Tz_PKT_ERR) ? ID_COMM_ERR : ID_BAD_IMAGE;
    }

    s = as608_Search(1, 0, AS608_LIB_SIZE, id, score);
    if (s == Search_OK)       return ID_OK;
    if (s == Search_NO_MATCH) return ID_NOT_FOUND;
    return ID_COMM_ERR;
}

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

            if (id >= AS608_LIB_SIZE) {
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
