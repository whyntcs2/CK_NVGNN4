/**
  ******************************************************************************
  * @file    stm32_boot.cpp
  * @brief   Nạp firmware STM32 qua bootloader UART trong ROM (tài liệu ST AN3155).
  *          Trình tự: BOOT0 = 1 và reset, đồng bộ, xóa, ghi, đọc lại, BOOT0 = 0 và reset.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include <LittleFS.h>
#include "stm32_boot.h"
#include "config.h"

/* Private define ------------------------------------------------------------*/
#define BL_ACK          0x79U  /*!< Bootloader chấp nhận */
#define BL_NACK         0x1FU  /*!< Bootloader từ chối */
#define BL_SYNC         0x7FU  /*!< Byte để bootloader tự dò baud */
#define BL_CMD_GET      0x00U  /*!< Đọc danh sách lệnh hỗ trợ */
#define BL_CMD_GET_ID   0x02U  /*!< Đọc mã chip */
#define BL_CMD_READ     0x11U  /*!< Đọc bộ nhớ */
#define BL_CMD_WRITE    0x31U  /*!< Ghi bộ nhớ */
#define BL_CMD_ERASE    0x43U  /*!< Xóa trang, số trang 1 byte */
#define BL_CMD_EXT_ERASE 0x44U /*!< Xóa trang, số trang 2 byte */

#define FLASH_BASE_ADDR 0x08000000UL /*!< Địa chỉ đầu flash của STM32 */
#define PAGE_SIZE       1024UL       /*!< Kích thước 1 trang flash */
#define BLOCK           256U         /*!< Số byte tối đa của 1 lệnh đọc / ghi */

/* Private function prototypes -----------------------------------------------*/
static void prvResetPulse(void);
static int  prvRead(uint32_t ulTimeoutMs);
static void prvFlushRx(void);
static int  prvWaitAck(uint32_t ulTimeoutMs);
static int  prvCommand(uint8_t ucCmd);
static int  prvSendAddress(uint32_t ulAddr);
static int  prvSync(void);
static int  prvGet(uint8_t *pucEraseCmd);
static int  prvGetId(void);
static int  prvErase(uint8_t ucEraseCmd, uint16_t usPages);
static int  prvErasePage(uint8_t ucEraseCmd, uint16_t usPage);
static int  prvWriteBlock(uint32_t ulAddr, const uint8_t *pucData, uint16_t usLen);
static int  prvReadBlock(uint32_t ulAddr, uint8_t *pucOut, uint16_t usLen);
static void prvUart(uint32_t ulConfig);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Cấu hình chân BOOT0 và NRST để STM32 chạy bình thường.
  * @param  None
  * @retval None
  */
void boot_init(void)
{
    pinMode(STM_BOOT0_PIN, OUTPUT);
    digitalWrite(STM_BOOT0_PIN, LOW);
    pinMode(STM_NRST_PIN, OUTPUT_OPEN_DRAIN); /* Open-drain: chỉ kéo xuống, không đẩy lên chân reset */
    digitalWrite(STM_NRST_PIN, HIGH);
}

/**
  * @brief  Reset STM32 để chạy firmware trong flash.
  * @param  None
  * @retval None
  */
void boot_run_app(void)
{
    digitalWrite(STM_BOOT0_PIN, LOW);
    prvResetPulse();
}

/**
  * @brief  Đổi mã lỗi thành nội dung hiện trên trang web.
  * @param  iErr: mã lỗi BOOT_xxx.
  * @retval Chuỗi mô tả lỗi.
  */
const char *boot_error_text(int iErr)
{
    switch (iErr) {
    case BOOT_OK:          return "Nap xong";
    case BOOT_ERR_SYNC:    return "Khong vao duoc bootloader STM32 (kiem tra day GPIO7-BOOT0, GPIO10-R, da rut jumper BOOT0, jumper BOOT1 o 0)";
    case BOOT_ERR_ID:      return "Chip khong phai STM32F103 trang 1KB";
    case BOOT_ERR_CMD:     return "Bootloader khong co lenh xoa";
    case BOOT_ERR_ERASE:   return "Loi xoa flash";
    case BOOT_ERR_WRITE:   return "Loi ghi flash";
    case BOOT_ERR_VERIFY:  return "Doc lai khong khop du lieu da ghi";
    case BOOT_ERR_SIZE:    return "Kich thuoc firmware khong hop le";
    default:               return "Loi khong ro";
    }
}

/**
  * @brief  Nạp file firmware vào STM32 và đọc lại kiểm tra.
  * @note   Bên gọi phải gọi link_suspend() trước. Hàm chạy lâu nên phải gọi trong task riêng.
  * @param  pcFilePath: đường dẫn file .bin trong LittleFS
  * @param  ulLen: kích thước firmware, phải chia hết cho 4
  * @param  pfProgress: hàm báo tiến độ.
  * @retval BOOT_OK nếu thành công, BOOT_ERR_xxx nếu lỗi.
  */
int boot_flash(const char *pcFilePath, uint32_t ulLen, BootProgress pfProgress)
{
    static uint8_t ucBuf[BLOCK];
    static uint8_t ucCheck[BLOCK];
    File     xFile;
    uint8_t  ucEraseCmd = 0;
    uint16_t usPages;
    uint16_t usChunk;
    uint32_t ulOff;
    uint32_t ulCurPage = 0xFFFFFFFFUL;
    uint8_t  ucPageTries = 0U;
    int      iErr = BOOT_OK;

    if (pcFilePath == NULL || ulLen == 0U || ulLen > STM_APP_BYTES || (ulLen & 3U) != 0U) {
        return BOOT_ERR_SIZE;
    }
    xFile = LittleFS.open(pcFilePath, "r");
    if (!xFile || (uint32_t)xFile.size() < ulLen) {
        if (xFile) { xFile.close(); }
        return BOOT_ERR_SIZE;
    }
    usPages = (uint16_t)((ulLen + PAGE_SIZE - 1UL) / PAGE_SIZE);

    pfProgress(2, "VAO BOOTLOADER");
    vTaskDelay(600 / portTICK_PERIOD_MS); /* Chờ STM32 đóng cửa và dừng việc đang làm */
    prvUart(SERIAL_8E1);                  /* Bootloader của ST dùng parity chẵn */
    digitalWrite(STM_BOOT0_PIN, HIGH);
    prvResetPulse();
    vTaskDelay(100 / portTICK_PERIOD_MS);

    /* Bước 1: đồng bộ, hỏi lệnh xóa và kiểm tra loại chip */
    if (!prvSync()) {
        iErr = BOOT_ERR_SYNC;
    } else if (!prvGet(&ucEraseCmd)) {
        iErr = BOOT_ERR_CMD;
    } else if (!prvGetId()) {
        iErr = BOOT_ERR_ID;
    }

    /* Bước 2: chỉ xóa các trang firmware sử dụng, giữ các trang dữ liệu ở cuối */
    if (iErr == BOOT_OK) {
        pfProgress(8, "XOA FLASH");
        if (!prvErase(ucEraseCmd, usPages)) {
            iErr = BOOT_ERR_ERASE;
        }
    }

    /* Bước 3: ghi từng khối 256 byte */
    for (ulOff = 0; iErr == BOOT_OK && ulOff < ulLen; ) {
        uint32_t ulPage = ulOff / PAGE_SIZE;
        if (ulPage != ulCurPage) {
            ulCurPage   = ulPage;
            ucPageTries = 0U;
        }
        usChunk = (uint16_t)(((ulLen - ulOff) > BLOCK) ? BLOCK : (ulLen - ulOff));
        if (xFile.read(ucBuf, usChunk) != usChunk) {
            iErr = BOOT_ERR_SIZE;
            break;
        }
        /* Ghi lỗi: đọc lại, nếu dữ liệu vẫn đúng thì đi tiếp.
           Nếu sai thì xóa và ghi lại cả trang, tối đa 3 lần cho mỗi trang. */
        if (!prvWriteBlock(FLASH_BASE_ADDR + ulOff, ucBuf, usChunk)) {
            if (prvReadBlock(FLASH_BASE_ADDR + ulOff, ucCheck, usChunk) &&
                memcmp(ucCheck, ucBuf, usChunk) == 0) {
            } else if (++ucPageTries < 3U && prvErasePage(ucEraseCmd, (uint16_t)ulPage)) {
                ulOff = ulPage * PAGE_SIZE;
                if (!xFile.seek(ulOff)) {
                    iErr = BOOT_ERR_SIZE;
                }
                continue;
            } else {
                iErr = (ucPageTries >= 3U) ? BOOT_ERR_WRITE : BOOT_ERR_ERASE;
                break;
            }
        }
        ulOff += usChunk;
        pfProgress((uint8_t)(10UL + ulOff * 50UL / ulLen), "GHI FLASH");
    }

    /* Bước 4: đọc lại toàn bộ và so với file */
    if (iErr == BOOT_OK && !xFile.seek(0)) {
        iErr = BOOT_ERR_SIZE;
    }
    for (ulOff = 0; iErr == BOOT_OK && ulOff < ulLen; ulOff += usChunk) {
        uint8_t ucTry;
        int     iOk = 0;
        usChunk = (uint16_t)(((ulLen - ulOff) > BLOCK) ? BLOCK : (ulLen - ulOff));
        if (xFile.read(ucBuf, usChunk) != usChunk) {
            iErr = BOOT_ERR_SIZE;
            break;
        }
        for (ucTry = 0; ucTry < 3U && !iOk; ucTry++) {
            iOk = prvReadBlock(FLASH_BASE_ADDR + ulOff, ucCheck, usChunk) &&
                  memcmp(ucCheck, ucBuf, usChunk) == 0;
        }
        if (!iOk) {
            iErr = BOOT_ERR_VERIFY;
        } else {
            pfProgress((uint8_t)(60UL + (ulOff + usChunk) * 38UL / ulLen), "KIEM TRA");
        }
    }
    xFile.close();

    /* Dù thành công hay lỗi cũng trả BOOT0 về 0, reset và trả UART về 8N1 */
    boot_run_app();
    prvUart(SERIAL_8N1);
    if (iErr == BOOT_OK) {
        pfProgress(100, "XONG");
    }
    return iErr;
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Cấu hình lại UART1.
  * @param  ulConfig: định dạng dữ liệu: SERIAL_8E1 hoặc SERIAL_8N1.
  * @retval None
  */
static void prvUart(uint32_t ulConfig)
{
    Serial1.end();
    Serial1.setRxBufferSize(1024);
    Serial1.begin(STM_BAUD, ulConfig, STM_UART_RX_PIN, STM_UART_TX_PIN);
}

/**
  * @brief  Tạo xung reset 20 ms cho STM32.
  * @param  None
  * @retval None
  */
static void prvResetPulse(void)
{
    digitalWrite(STM_NRST_PIN, LOW);
    vTaskDelay(20 / portTICK_PERIOD_MS);
    digitalWrite(STM_NRST_PIN, HIGH);
}

/**
  * @brief  Đọc 1 byte từ bootloader.
  * @param  ulTimeoutMs: thời gian chờ tối đa, đơn vị ms.
  * @retval Giá trị byte, -1 nếu hết giờ.
  */
static int prvRead(uint32_t ulTimeoutMs)
{
    uint32_t ulStart = millis();

    while (millis() - ulStart < ulTimeoutMs) {
        if (Serial1.available() > 0) {
            return Serial1.read();
        }
        vTaskDelay(1);
    }
    return -1;
}

/**
  * @brief  Bỏ các byte còn lại trong bộ đệm nhận.
  * @param  None
  * @retval None
  */
static void prvFlushRx(void)
{
    while (Serial1.available() > 0) {
        (void)Serial1.read();
    }
}

/**
  * @brief  Chờ bootloader trả ACK.
  * @param  ulTimeoutMs: thời gian chờ tối đa, đơn vị ms.
  * @retval 1 nếu nhận được ACK, 0 nếu NACK hoặc hết giờ.
  */
static int prvWaitAck(uint32_t ulTimeoutMs)
{
    return (prvRead(ulTimeoutMs) == (int)BL_ACK) ? 1 : 0;
}

/**
  * @brief  Gửi 1 lệnh gồm mã lệnh và bản đảo bit.
  * @param  ucCmd: mã lệnh BL_CMD_xxx.
  * @retval 1 nếu nhận được ACK, 0 nếu không.
  */
static int prvCommand(uint8_t ucCmd)
{
    uint8_t b[2];

    b[0] = ucCmd;
    b[1] = (uint8_t)(ucCmd ^ 0xFFU);
    prvFlushRx();
    Serial1.write(b, 2);
    return prvWaitAck(1000);
}

/**
  * @brief  Gửi địa chỉ 4 byte (big-endian) và checksum XOR.
  * @param  ulAddr: địa chỉ bộ nhớ của STM32.
  * @retval 1 nếu nhận được ACK, 0 nếu không.
  */
static int prvSendAddress(uint32_t ulAddr)
{
    uint8_t b[5];

    b[0] = (uint8_t)(ulAddr >> 24);
    b[1] = (uint8_t)(ulAddr >> 16);
    b[2] = (uint8_t)(ulAddr >> 8);
    b[3] = (uint8_t)ulAddr;
    b[4] = (uint8_t)(b[0] ^ b[1] ^ b[2] ^ b[3]);
    Serial1.write(b, 5);
    return prvWaitAck(1000);
}

/**
  * @brief  Gửi byte đồng bộ để bootloader dò baud, thử tối đa 5 lần.
  * @param  None
  * @retval 1 nếu bootloader trả lời, 0 nếu không.
  */
static int prvSync(void)
{
    uint8_t ucTry;
    int     r;

    for (ucTry = 0; ucTry < 5U; ucTry++) {
        prvFlushRx();
        Serial1.write((uint8_t)BL_SYNC);
        r = prvRead(300);
        /* NACK nghĩa là bootloader đã đồng bộ từ trước */
        if (r == (int)BL_ACK || r == (int)BL_NACK) {
            return 1;
        }
    }
    return 0;
}

/**
  * @brief  Đọc danh sách lệnh để biết bootloader dùng lệnh xóa nào.
  * @param  pucEraseCmd: BL_CMD_ERASE hoặc BL_CMD_EXT_ERASE.
  * @retval 1 nếu thành công, 0 nếu lỗi hoặc không có lệnh xóa.
  */
static int prvGet(uint8_t *pucEraseCmd)
{
    int n, i, c;

    if (!prvCommand(BL_CMD_GET)) {
        return 0;
    }
    n = prvRead(500);
    if (n < 0) {
        return 0;
    }
    (void)prvRead(500); /* Version của bootloader, không dùng */
    for (i = 0; i < n; i++) {
        c = prvRead(500);
        if (c == (int)BL_CMD_ERASE || c == (int)BL_CMD_EXT_ERASE) {
            *pucEraseCmd = (uint8_t)c;
        }
    }
    return (prvWaitAck(500) && *pucEraseCmd != 0U) ? 1 : 0;
}

/**
  * @brief  Kiểm tra chip là STM32F103 loại có trang flash 1 KB.
  * @param  None
  * @retval 1 nếu đúng, 0 nếu sai chip hoặc lỗi.
  */
static int prvGetId(void)
{
    int      n, hi, lo;
    uint16_t usPid;

    if (!prvCommand(BL_CMD_GET_ID)) {
        return 0;
    }
    n  = prvRead(500);
    hi = prvRead(500);
    lo = prvRead(500);
    if (n != 1 || hi < 0 || lo < 0 || !prvWaitAck(500)) {
        return 0;
    }
    usPid = (uint16_t)((hi << 8) | lo);
    return (usPid == 0x410U || usPid == 0x412U) ? 1 : 0; /* 0x410: medium-density, 0x412: low-density */
}

/**
  * @brief  Xóa 1 trang flash.
  * @param  ucEraseCmd: lệnh xóa mà bootloader hỗ trợ
  * @param  usPage: số thứ tự trang.
  * @retval 1 nếu thành công, 0 nếu lỗi.
  */
static int prvErasePage(uint8_t ucEraseCmd, uint16_t usPage)
{
    uint8_t b[3];

    if (!prvCommand(ucEraseCmd)) {
        return 0;
    }
    if (ucEraseCmd == BL_CMD_ERASE) {
        /* Số trang trừ 1
           số thứ tự trang
           checksum XOR */
        b[0] = 0U;
        b[1] = (uint8_t)usPage;
        b[2] = b[1];
        Serial1.write(b, 3);
    } else {
        uint8_t b4[5] = { 0U, 0U, (uint8_t)(usPage >> 8), (uint8_t)usPage, 0U };
        b4[4] = (uint8_t)(b4[2] ^ b4[3]);
        Serial1.write(b4, 5);
    }
    return prvWaitAck(2000);
}

/**
  * @brief  Xóa các trang từ trang 0.
  * @param  ucEraseCmd: lệnh xóa mà bootloader hỗ trợ
  * @param  usPages: số trang cần xóa.
  * @retval 1 nếu thành công, 0 nếu lỗi.
  */
static int prvErase(uint8_t ucEraseCmd, uint16_t usPages)
{
    uint8_t  ucCks = 0;
    uint8_t  b[2];
    uint16_t i;

    if (!prvCommand(ucEraseCmd)) {
        return 0;
    }
    if (ucEraseCmd == BL_CMD_ERASE) {
        b[0] = (uint8_t)(usPages - 1U);
        Serial1.write(b, 1);
        ucCks = b[0];
        for (i = 0; i < usPages; i++) {
            b[0] = (uint8_t)i;
            Serial1.write(b, 1);
            ucCks ^= b[0];
        }
        Serial1.write(&ucCks, 1);
    } else {
        b[0] = (uint8_t)((usPages - 1U) >> 8);
        b[1] = (uint8_t)(usPages - 1U);
        Serial1.write(b, 2);
        ucCks = (uint8_t)(b[0] ^ b[1]);
        for (i = 0; i < usPages; i++) {
            b[0] = (uint8_t)(i >> 8);
            b[1] = (uint8_t)i;
            Serial1.write(b, 2);
            ucCks ^= (uint8_t)(b[0] ^ b[1]);
        }
        Serial1.write(&ucCks, 1);
    }
    return prvWaitAck(10000);
}

/**
  * @brief  Ghi 1 khối vào flash.
  * @param  ulAddr: địa chỉ cần ghi
  * @param  pucData: dữ liệu cần ghi
  * @param  usLen: số byte, từ 4 đến 256 và chia hết cho 4.
  * @retval 1 nếu thành công, 0 nếu lỗi.
  */
static int prvWriteBlock(uint32_t ulAddr, const uint8_t *pucData, uint16_t usLen)
{
    uint8_t  ucN = (uint8_t)(usLen - 1U);
    uint8_t  ucCks = ucN;
    uint16_t i;

    if (!prvCommand(BL_CMD_WRITE) || !prvSendAddress(ulAddr)) {
        return 0;
    }
    /* Checksum là XOR của số byte trừ 1 và toàn bộ dữ liệu */
    for (i = 0; i < usLen; i++) {
        ucCks ^= pucData[i];
    }
    Serial1.write(&ucN, 1);
    Serial1.write(pucData, usLen);
    Serial1.write(&ucCks, 1);
    return prvWaitAck(2000);
}

/**
  * @brief  Đọc 1 khối từ flash.
  * @param  ulAddr: địa chỉ cần đọc
  * @param  pucOut: bộ đệm nhận dữ liệu
  * @param  usLen: số byte, từ 1 đến 256.
  * @retval 1 nếu thành công, 0 nếu lỗi.
  */
static int prvReadBlock(uint32_t ulAddr, uint8_t *pucOut, uint16_t usLen)
{
    uint8_t  b[2];
    uint16_t i;
    int      c;

    if (!prvCommand(BL_CMD_READ) || !prvSendAddress(ulAddr)) {
        return 0;
    }
    b[0] = (uint8_t)(usLen - 1U);
    b[1] = (uint8_t)(b[0] ^ 0xFFU);
    Serial1.write(b, 2);
    if (!prvWaitAck(1000)) {
        return 0;
    }
    for (i = 0; i < usLen; i++) {
        c = prvRead(500);
        if (c < 0) {
            return 0;
        }
        pucOut[i] = (uint8_t)c;
    }
    return 1;
}
