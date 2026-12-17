#include "oled.h"
#include "i2c.h"

#define OLED_CTRL_COMMAND        0x00U
#define OLED_CTRL_DATA           0x40U
#define OLED_WIDTH               128U

static uint8_t ucBuf[1U + OLED_WIDTH];

static uint8_t oled_send(const uint8_t *data, uint16_t len)
{
    return (uint8_t)(i2c_write(OLED_I2C_ADDRESS, data, len) == I2C_OK);
}

static const uint8_t *font(char c)
{
    static const uint8_t blank[5] = {0,0,0,0,0};
    static const uint8_t letters[26][5] = {
        {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36},
        {0x3E,0x41,0x41,0x41,0x22}, {0x7F,0x41,0x41,0x22,0x1C},
        {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
        {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F},
        {0x00,0x41,0x7F,0x41,0x00}, {0x20,0x40,0x41,0x3F,0x01},
        {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
        {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F},
        {0x3E,0x41,0x41,0x41,0x3E}, {0x7F,0x09,0x09,0x09,0x06},
        {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
        {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01},
        {0x3F,0x40,0x40,0x40,0x3F}, {0x1F,0x20,0x40,0x20,0x1F},
        {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
        {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}
    };
    static const uint8_t digits[10][5] = {
        {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
        {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31},
        {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39},
        {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
        {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}
    };
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == '>') {
        static const uint8_t arrow[5] = {0x00,0x41,0x22,0x14,0x08};
        return arrow;
    }
    if (c == '-') { static const uint8_t g[5] = {8,8,8,8,8}; return g; }
    if (c == ':') { static const uint8_t g[5] = {0,0x36,0x36,0,0}; return g; }
    if (c == '/') { static const uint8_t g[5] = {0x20,0x10,8,4,2}; return g; }
    if (c == '#') { static const uint8_t g[5] = {0x14,0x7F,0x14,0x7F,0x14}; return g; }
    if (c == '!') { static const uint8_t g[5] = {0,0,0x5F,0,0}; return g; }
    if (c == '[') { static const uint8_t g[5] = {0,0x7F,0x41,0x41,0}; return g; }
    if (c == ']') { static const uint8_t g[5] = {0,0x41,0x41,0x7F,0}; return g; }
    if (c == '.') { static const uint8_t g[5] = {0,0x60,0x60,0,0}; return g; }
    if (c == '*') { static const uint8_t g[5] = {0x14,0x08,0x3E,0x08,0x14}; return g; }
    if (c == '<') { static const uint8_t g[5] = {0x08,0x14,0x22,0x41,0x00}; return g; }
    if (c == '?') { static const uint8_t g[5] = {0x02,0x01,0x51,0x09,0x06}; return g; }
    return blank;
}

static uint8_t oled_set_page(uint8_t page)
{
    const uint8_t cmd[4] = {OLED_CTRL_COMMAND, (uint8_t)(0xB0U | page), 0x00U, 0x10U};
    return oled_send(cmd, sizeof(cmd));
}

static uint8_t oled_line_once(uint8_t page, const char *text, uint8_t inverse)
{
    static const uint8_t blank[5] = {0,0,0,0,0};
    const uint8_t *columns;
    uint16_t n = 0U;
    uint8_t i;
    uint8_t col;
    uint8_t value;

    ucBuf[n++] = OLED_CTRL_DATA;
    for (i = 0U; i < 21U; ++i) {
        columns = (*text != '\0') ? font(*text++) : blank;
        for (col = 0U; col < 6U; ++col) {
            value = (col < 5U) ? columns[col] : 0x00U;
            if (inverse) {
                value = (uint8_t)(value ^ 0x7FU);
            }
            ucBuf[n++] = value;
        }
    }
    return (uint8_t)(oled_set_page(page) && oled_send(ucBuf, n));
}

static uint8_t oled_clear_page(uint8_t page)
{
    uint16_t col;

    ucBuf[0] = OLED_CTRL_DATA;
    for (col = 1U; col <= OLED_WIDTH; ++col) {
        ucBuf[col] = 0x00U;
    }
    return (uint8_t)(oled_set_page(page) && oled_send(ucBuf, 1U + OLED_WIDTH));
}

void oled_write_line(uint8_t page, const char *text, uint8_t inverse)
{
    if (!oled_line_once(page, text, inverse)) {
        i2c_recover();
        (void)oled_line_once(page, text, inverse);
    }
}

void oled_clear(void)
{
    uint8_t page;
    for (page = 0U; page < 8U; ++page) {
        if (!oled_clear_page(page)) {
            i2c_recover();
            (void)oled_clear_page(page);
        }
    }
}

void oled_init(void)
{
    i2c_init(100000U);

    static const uint8_t init_cmds[] = {
        OLED_CTRL_COMMAND,
        0xAEU,
        0xD5U, 0x80U,
        0xA8U, 0x3FU,
        0xD3U, 0x00U,
        0x40U, 0x8DU, 0x14U,
        0x20U, 0x02U,
        0xA1U, 0xC8U,
        0xDAU, 0x12U,
        0x81U, 0x7FU,
        0xD9U, 0xF1U,
        0xDBU, 0x40U,
        0xA4U, 0xA6U
    };
    static const uint8_t display_on[] = {OLED_CTRL_COMMAND, 0xAFU};

    if (!oled_send(init_cmds, sizeof(init_cmds))) {
        i2c_recover();
        (void)oled_send(init_cmds, sizeof(init_cmds));
    }
    oled_clear();
    (void)oled_send(display_on, sizeof(display_on));
}