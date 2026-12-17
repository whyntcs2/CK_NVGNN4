#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "comm_protocol.h"
#include "aes_gcm.h"

static void test_le_and_crc(void)
{
    uint8_t buf[8];
    const uint8_t check[] = "123456789";

    Comm_PutLe(buf, 0x1122334455667788ULL, 8U);
    assert(buf[0] == 0x88U && buf[7] == 0x11U);
    assert(Comm_GetLe(buf, 8U) == 0x1122334455667788ULL);
    assert(Comm_GetLe(buf, 4U) == 0x55667788ULL);
    assert(Comm_GetLe(buf, 2U) == 0x7788ULL);

    assert(Comm_Crc16(check, 9U) == 0x29B1U);
    assert((~Comm_Crc32Update(0xFFFFFFFFUL, check, 9U)) == 0xCBF43926UL);
}

static void test_comm_frame_parser(void)
{
    Comm_Frame  in = {0}, out = {0};
    Comm_Parser parser;
    uint8_t     wire[COMM_FRAME_MAX];
    uint8_t     wire2[COMM_FRAME_MAX];
    size_t      n1, n2, i;

    memset(&parser, 0, sizeof(parser));
    in.type     = COMM_LOG;
    in.sequence = 0x1234U;
    in.length   = 5U;
    memcpy(in.payload, "HELLO", 5U);

    assert(Comm_Encode(&in, wire, 10U) == 0U);
    n1 = Comm_Encode(&in, wire, sizeof(wire));
    assert(n1 == 15U);

    Comm_ParserFeed(&parser, 0x00U);
    Comm_ParserFeed(&parser, 0xA5U);
    Comm_ParserFeed(&parser, 0x5AU);
    Comm_ParserFeed(&parser, 0x01U);
    Comm_ParserFeed(&parser, COMM_CMD);
    Comm_ParserFeed(&parser, 0xFFU);
    Comm_ParserFeed(&parser, 0x00U);
    for (i = 0U; i < n1; i++) {
        Comm_ParserFeed(&parser, wire[i]);
    }
    assert(Comm_ParserNext(&parser, &out) == 1);
    assert(out.type == COMM_LOG && out.sequence == 0x1234U && out.length == 5U);
    assert(memcmp(out.payload, "HELLO", 5U) == 0);
    assert(Comm_ParserNext(&parser, &out) == 0);

    in.type     = COMM_STATUS;
    in.sequence = 7U;
    in.length   = 4U;
    memcpy(in.payload, "\x01\x01\x05\x00", 4U);
    n2 = Comm_Encode(&in, wire2, sizeof(wire2));
    wire[n1 - 1U] ^= 0x01U;
    for (i = 0U; i < n1; i++) {
        Comm_ParserFeed(&parser, wire[i]);
    }
    for (i = 0U; i < n2; i++) {
        Comm_ParserFeed(&parser, wire2[i]);
    }
    assert(Comm_ParserNext(&parser, &out) == 1);
    assert(out.type == COMM_STATUS && out.sequence == 7U && out.length == 4U);

    for (i = 0U; i < COMM_FRAME_MAX + 32U; i++) {
        Comm_ParserFeed(&parser, (uint8_t)i);
    }
    for (i = 0U; i < n2; i++) {
        Comm_ParserFeed(&parser, wire2[i]);
    }
    assert(Comm_ParserNext(&parser, &out) == 1);
    assert(out.type == COMM_STATUS && out.sequence == 7U);
}

static void test_aes_gcm_nist_and_cross(void)
{
    AesGcm ctx;
    uint8_t out[64];
    uint8_t tag[16];

    {
        const uint8_t key[16] = {0};
        const uint8_t iv[12]  = {0};
        const uint8_t exp_tag[16] = {
            0x58, 0xe2, 0xfc, 0xce, 0xfa, 0x7e, 0x30, 0x61,
            0x36, 0x7f, 0x1d, 0x57, 0xa4, 0xe7, 0x45, 0x5a
        };
        AesGcm_Init(&ctx, key);
        AesGcm_Encrypt(&ctx, iv, NULL, 0U, NULL, NULL, 0U, tag);
        assert(memcmp(tag, exp_tag, 16U) == 0);
        assert(AesGcm_Decrypt(&ctx, iv, NULL, 0U, NULL, NULL, 0U, tag) == 1);
    }

    {
        const uint8_t key[16] = {0};
        const uint8_t iv[12]  = {0};
        const uint8_t pt[16]  = {0};
        const uint8_t exp_ct[16] = {
            0x03, 0x88, 0xda, 0xce, 0x60, 0xb6, 0xa3, 0x92,
            0xf3, 0x28, 0xc2, 0xb9, 0x71, 0xb2, 0xfe, 0x78
        };
        const uint8_t exp_tag[16] = {
            0xab, 0x6e, 0x47, 0xd4, 0x2c, 0xec, 0x13, 0xbd,
            0xf5, 0x3a, 0x67, 0xb2, 0x12, 0x57, 0xbd, 0xdf
        };
        AesGcm_Init(&ctx, key);
        memcpy(out, pt, 16U);
        AesGcm_Encrypt(&ctx, iv, NULL, 0U, out, out, 16U, tag);
        assert(memcmp(out, exp_ct, 16U) == 0);
        assert(memcmp(tag, exp_tag, 16U) == 0);
        assert(AesGcm_Decrypt(&ctx, iv, NULL, 0U, out, out, 16U, tag) == 1);
        assert(memcmp(out, pt, 16U) == 0);
    }

    {
        const uint8_t key[16] = {
            0xfe, 0xff, 0xe9, 0x92, 0x86, 0x65, 0x73, 0x1c,
            0x6d, 0x6a, 0x8f, 0x94, 0x67, 0x30, 0x83, 0x08
        };
        const uint8_t iv[12] = {
            0xca, 0xfe, 0xba, 0xbe, 0xfa, 0xce, 0xdb, 0xad, 0xde, 0xca, 0xf8, 0x88
        };
        const uint8_t aad[20] = {
            0xfe, 0xed, 0xfa, 0xce, 0xde, 0xad, 0xbe, 0xef, 0xfe, 0xed,
            0xfa, 0xce, 0xde, 0xad, 0xbe, 0xef, 0xab, 0xad, 0xda, 0xd2
        };
        const uint8_t pt[60] = {
            0xd9, 0x31, 0x32, 0x25, 0xf8, 0x84, 0x06, 0xe5, 0xa5, 0x59, 0x09, 0xc5,
            0xaf, 0xf5, 0x26, 0x9a, 0x86, 0xa7, 0xa9, 0x53, 0x15, 0x34, 0xf7, 0xda,
            0x2e, 0x4c, 0x30, 0x3d, 0x8a, 0x31, 0x8a, 0x72, 0x1c, 0x3c, 0x0c, 0x95,
            0x95, 0x68, 0x09, 0x53, 0x2f, 0xcf, 0x0e, 0x24, 0x49, 0xa6, 0xb5, 0x25,
            0xb1, 0x6a, 0xed, 0xf5, 0xaa, 0x0d, 0xe6, 0x57, 0xba, 0x63, 0x7b, 0x39
        };
        const uint8_t exp_ct[60] = {
            0x42, 0x83, 0x1e, 0xc2, 0x21, 0x77, 0x74, 0x24, 0x4b, 0x72, 0x21, 0xb7,
            0x84, 0xd0, 0xd4, 0x9c, 0xe3, 0xaa, 0x21, 0x2f, 0x2c, 0x02, 0xa4, 0xe0,
            0x35, 0xc1, 0x7e, 0x23, 0x29, 0xac, 0xa1, 0x2e, 0x21, 0xd5, 0x14, 0xb2,
            0x54, 0x66, 0x93, 0x1c, 0x7d, 0x8f, 0x6a, 0x5a, 0xac, 0x84, 0xaa, 0x05,
            0x1b, 0xa3, 0x0b, 0x39, 0x6a, 0x0a, 0xac, 0x97, 0x3d, 0x58, 0xe0, 0x91
        };
        const uint8_t exp_tag[16] = {
            0x5b, 0xc9, 0x4f, 0xbc, 0x32, 0x21, 0xa5, 0xdb,
            0x94, 0xfa, 0xe9, 0x5a, 0xe7, 0x12, 0x1a, 0x47
        };
        uint8_t bad_tag[16];
        uint8_t zeros[60] = {0};

        AesGcm_Init(&ctx, key);
        AesGcm_Encrypt(&ctx, iv, aad, sizeof(aad), pt, out, sizeof(pt), tag);
        assert(memcmp(out, exp_ct, sizeof(pt)) == 0);
        assert(memcmp(tag, exp_tag, 16U) == 0);

        memcpy(bad_tag, tag, 16U);
        bad_tag[0] ^= 1U;
        assert(AesGcm_Decrypt(&ctx, iv, aad, sizeof(aad), exp_ct, out, sizeof(pt), bad_tag) == 0);
        assert(memcmp(out, zeros, sizeof(pt)) == 0);

        {
            uint8_t bad_aad[20];
            memcpy(bad_aad, aad, sizeof(aad));
            bad_aad[5] ^= 0x80U;
            assert(AesGcm_Decrypt(&ctx, iv, bad_aad, sizeof(aad), exp_ct, out, sizeof(pt), tag) == 0);
        }

        assert(AesGcm_Decrypt(&ctx, iv, aad, sizeof(aad), exp_ct, out, sizeof(pt), tag) == 1);
        assert(memcmp(out, pt, sizeof(pt)) == 0);
    }

    {
        const uint8_t key[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
        const uint8_t pkt[50] = {
            0x01, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x7b, 0x00, 0x00, 0x00,
            0xac, 0x5f, 0x66, 0x23, 0x40, 0x38, 0x41, 0x8a, 0xab, 0x18, 0xd3, 0x01,
            0x25, 0x48, 0x03, 0xef, 0x96, 0x6e, 0x98, 0x19, 0xa1, 0xd5,
            0x64, 0x02, 0xe5, 0x71, 0x23, 0x8d, 0x6f, 0x7b, 0xab, 0x39, 0xa0, 0x6c,
            0xa2, 0x47, 0x23, 0x6f
        };
        AesGcm_Init(&ctx, key);
        assert(AesGcm_Decrypt(&ctx, pkt, NULL, 0U, pkt + 12, out, 22U, pkt + 34) == 1);
    }
}

int main(void)
{
    test_le_and_crc();
    test_comm_frame_parser();
    test_aes_gcm_nist_and_cross();
    printf("All native C tests passed.\n");
    return 0;
}
