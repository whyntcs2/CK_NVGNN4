/**
  ******************************************************************************
  * @file    comm_protocol.c
  * @brief   Đóng gói, tách khung UART và tính CRC. Dùng chung cho STM32 và ESP32.
  *          Số nhiều byte được ghi/đọc từng byte để không phụ thuộc padding của struct.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "comm_protocol.h"
#include <string.h>

/**
  * @brief  Ghi 1 số nguyên ra mảng byte theo thứ tự little-endian.
  * @param  out: mảng đích, phải đủ chỗ cho bytes byte
  * @param  value: giá trị cần ghi
  * @param  bytes: số byte cần ghi, từ 1 đến 8.
  * @retval None
  */
void Comm_PutLe(uint8_t *out, uint64_t value, size_t bytes)
{
    size_t i;
    for (i = 0; i < bytes; ++i) { out[i] = (uint8_t)(value >> (8U * i)); }
}

/**
  * @brief  Đọc 1 số nguyên little-endian từ mảng byte.
  * @param  in: mảng nguồn, không cần căn hàng (aligned)
  * @param  bytes: số byte cần đọc, từ 1 đến 8.
  * @retval Giá trị đọc được.
  */
uint64_t Comm_GetLe(const uint8_t *in, size_t bytes)
{
    uint64_t value = 0;
    size_t i;
    for (i = 0; i < bytes; ++i) { value |= (uint64_t)in[i] << (8U * i); }
    return value;
}

/**
  * @brief  Tính CRC-16/CCITT-FALSE (đa thức 0x1021, giá trị đầu 0xFFFF).
  * @param  data: dữ liệu cần tính
  * @param  length: số byte dữ liệu.
  * @retval Giá trị CRC16.
  */
uint16_t Comm_Crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    size_t i;
    unsigned bit;
    for (i = 0; i < length; ++i) {
        /* Đưa byte mới vào 8 bit cao rồi chia đa thức từng bit */
        crc ^= (uint16_t)data[i] << 8;
        for (bit = 0; bit < 8U; ++bit) {
            crc = (uint16_t)((crc & 0x8000U) ? ((uint32_t)crc << 1) ^ 0x1021U : (uint32_t)crc << 1);
        }
    }
    return crc;
}

/**
  * @brief  Cập nhật CRC-32 (đa thức đảo 0xEDB88320) với một đoạn dữ liệu.
  * @note   Có thể gọi nhiều lần liên tiếp cho dữ liệu dài. Bên gọi khởi đầu bằng
  *   0xFFFFFFFF và đảo bit kết quả sau đoạn cuối cùng.
  * @param  crc: giá trị CRC đang có
  * @param  data: đoạn dữ liệu tiếp theo
  * @param  length: số byte của đoạn dữ liệu.
  * @retval Giá trị CRC sau khi cập nhật (chưa đảo bit).
  */
uint32_t Comm_Crc32Update(uint32_t crc, const uint8_t *data, size_t length)
{
    size_t i;
    unsigned bit;
    for (i = 0; i < length; ++i) {
        crc ^= data[i];
        for (bit = 0; bit < 8U; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
        }
    }
    return crc;
}

/**
  * @brief  Đóng gói 1 khung thành chuỗi byte sẵn sàng gửi qua UART.
  * @param  frame: khung cần gửi
  * @param  out: bộ đệm nhận kết quả
  * @param  capacity: kích thước của bộ đệm out.
  * @retval Tổng số byte của khung, 0 nếu tham số sai hoặc bộ đệm không đủ.
  */
size_t Comm_Encode(const Comm_Frame *frame, uint8_t *out, size_t capacity)
{
    /* Kiểm tra tham số trước khi ghi bất kỳ byte nào */
    if (frame == NULL || out == NULL || frame->length > COMM_PAYLOAD_MAX ||
        capacity < frame->length + 10U) { return 0; }
    out[0] = 0xA5U; /* 2 byte đánh dấu đầu khung */
    out[1] = 0x5AU;
    out[2] = 1U; /* Phiên bản giao thức */
    out[3] = frame->type;
    Comm_PutLe(out + 4, frame->length, 2);
    Comm_PutLe(out + 6, frame->sequence, 2);
    memcpy(out + 8, frame->payload, frame->length);
    /* CRC tính từ byte version đến hết payload, không gồm A5 5A */
    Comm_PutLe(out + 8 + frame->length, Comm_Crc16(out + 2, frame->length + 6U), 2);
    return frame->length + 10U;
}

/**
  * @brief  Bỏ một số byte ở đầu bộ đệm và dồn phần còn lại lên.
  * @param  parser: bộ đệm nhận
  * @param  count: số byte cần bỏ.
  * @retval None
  */
static void prvDiscard(Comm_Parser *parser, uint16_t count)
{
    memmove(parser->bytes, parser->bytes + count, parser->used - count);
    parser->used = (uint16_t)(parser->used - count);
}

/**
  * @brief  Thêm 1 byte vừa nhận vào bộ đệm. Bộ đệm đầy thì bỏ byte cũ nhất.
  * @param  parser: bộ đệm nhận
  * @param  byte: byte vừa nhận từ UART.
  * @retval None
  */
void Comm_ParserFeed(Comm_Parser *parser, uint8_t byte)
{
    if (parser->used == COMM_FRAME_MAX) { prvDiscard(parser, 1); }
    parser->bytes[parser->used++] = byte;
}

/**
  * @brief  Lấy khung hợp lệ tiếp theo ra khỏi bộ đệm.
  * @note   Gọi lặp lại đến khi trả về 0, vì bộ đệm có thể chứa nhiều hơn 1 khung.
  * @param  parser: bộ đệm nhận
  * @param  frame: nơi chứa khung lấy được.
  * @retval 1 nếu lấy được 1 khung, 0 nếu chưa đủ dữ liệu.
  */
int Comm_ParserNext(Comm_Parser *parser, Comm_Frame *frame)
{
    uint16_t length;
    while (parser->used >= 2U) {
        /* Chưa đúng A5 5A: trượt 1 byte để tìm đầu khung */
        if (parser->bytes[0] != 0xA5U || parser->bytes[1] != 0x5AU) { prvDiscard(parser, 1); continue; }
        if (parser->used < 8U) { return 0; } /* Chưa đủ header, chờ thêm */
        length = (uint16_t)Comm_GetLe(parser->bytes + 4, 2);
        /* Sai version hoặc độ dài vô lý: đây không phải đầu khung thật */
        if (parser->bytes[2] != 1U || length > COMM_PAYLOAD_MAX) { prvDiscard(parser, 1); continue; }
        if (parser->used < length + 10U) { return 0; } /* Chưa nhận đủ khung, chờ thêm */
        /* CRC sai: chỉ bỏ 1 byte, vì khung đúng có thể nằm ngay sau đó */
        if (Comm_Crc16(parser->bytes + 2, length + 6U) != Comm_GetLe(parser->bytes + 8 + length, 2)) {
            prvDiscard(parser, 1); continue;
        }
        /* Khung hợp lệ: chép ra ngoài rồi bỏ khỏi bộ đệm */
        frame->type = parser->bytes[3];
        frame->length = length;
        frame->sequence = (uint16_t)Comm_GetLe(parser->bytes + 6, 2);
        memcpy(frame->payload, parser->bytes + 8, length);
        prvDiscard(parser, (uint16_t)(length + 10U));
        return 1;
    }
    return 0;
}
