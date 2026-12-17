#include "comm_protocol.h"
#include <string.h>

void Comm_PutLe(uint8_t *out, uint64_t value, size_t bytes)
{
    size_t i;
    for (i = 0; i < bytes; ++i) { out[i] = (uint8_t)(value >> (8U * i)); }
}
uint64_t Comm_GetLe(const uint8_t *in, size_t bytes)
{
    uint64_t value = 0;
    size_t i;
    for (i = 0; i < bytes; ++i) { value |= (uint64_t)in[i] << (8U * i); }
    return value;
}
uint16_t Comm_Crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    size_t i;
    unsigned bit;
    for (i = 0; i < length; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (bit = 0; bit < 8U; ++bit) {
            crc = (uint16_t)((crc & 0x8000U) ? ((uint32_t)crc << 1) ^ 0x1021U : (uint32_t)crc << 1);
        }
    }
    return crc;
}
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
size_t Comm_Encode(const Comm_Frame *frame, uint8_t *out, size_t capacity)
{
    if (frame == NULL || out == NULL || frame->length > COMM_PAYLOAD_MAX ||
        capacity < frame->length + 10U) { return 0; }
    out[0] = 0xA5U;
    out[1] = 0x5AU;
    out[2] = 1U;
    out[3] = frame->type;
    Comm_PutLe(out + 4, frame->length, 2);
    Comm_PutLe(out + 6, frame->sequence, 2);
    memcpy(out + 8, frame->payload, frame->length);
    Comm_PutLe(out + 8 + frame->length, Comm_Crc16(out + 2, frame->length + 6U), 2);
    return frame->length + 10U;
}
static void prvDiscard(Comm_Parser *parser, uint16_t count)
{
    memmove(parser->bytes, parser->bytes + count, parser->used - count);
    parser->used = (uint16_t)(parser->used - count);
}
void Comm_ParserFeed(Comm_Parser *parser, uint8_t byte)
{
    if (parser->used == COMM_FRAME_MAX) { prvDiscard(parser, 1); }
    parser->bytes[parser->used++] = byte;
}
int Comm_ParserNext(Comm_Parser *parser, Comm_Frame *frame)
{
    uint16_t length;
    while (parser->used >= 2U) {
        if (parser->bytes[0] != 0xA5U || parser->bytes[1] != 0x5AU) { prvDiscard(parser, 1); continue; }
        if (parser->used < 8U) { return 0; }
        length = (uint16_t)Comm_GetLe(parser->bytes + 4, 2);
        if (parser->bytes[2] != 1U || length > COMM_PAYLOAD_MAX) { prvDiscard(parser, 1); continue; }
        if (parser->used < length + 10U) { return 0; }
        if (Comm_Crc16(parser->bytes + 2, length + 6U) != Comm_GetLe(parser->bytes + 8 + length, 2)) {
            prvDiscard(parser, 1); continue;
        }
        frame->type = parser->bytes[3];
        frame->length = length;
        frame->sequence = (uint16_t)Comm_GetLe(parser->bytes + 6, 2);
        memcpy(frame->payload, parser->bytes + 8, length);
        prvDiscard(parser, (uint16_t)(length + 10U));
        return 1;
    }
    return 0;
}
