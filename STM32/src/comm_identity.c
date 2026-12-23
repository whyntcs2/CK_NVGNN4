/**
  ******************************************************************************
  * @file    comm_identity.c
  * @brief   Cấp boot ID: mỗi lần khởi động lấy số lớn nhất đã lưu cộng 1.
  *          Boot ID nằm trong IV của AES-GCM nên không bao giờ được dùng lại.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "comm_identity.h"
#include "stm32f10x_flash.h"

/* Private define ------------------------------------------------------------*/
#define ID_PAGE0 0x0800F000UL         /*!< Trang 60 của flash */
#define ID_PAGE1 0x0800F400UL         /*!< Trang 61, dùng luân phiên với trang 60 */
#define ID_STRIDE 12UL                /*!< Mỗi ô: giá trị (4), đảo bit (4), dấu hoàn tất (2), dư (2) */
#define ID_SLOTS (1024UL / ID_STRIDE) /*!< 85 ô trên 1 trang 1 KB */
#define ID_MARKER 0xA75AU             /*!< Ghi sau cùng, đánh dấu ô đã ghi xong */
#define READ32(addr) (*(volatile const uint32_t *)(addr))
#define READ16(addr) (*(volatile const uint16_t *)(addr))

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Lấy boot ID mới và ghi vào flash trước khi sử dụng.
  * @note   Chỉ gọi 1 lần, trước khi scheduler chạy.
  * @param  boot: nơi ghi boot ID, chỉ hợp lệ khi trả về 1.
  * @retval 1 nếu thành công, 0 nếu lỗi flash hoặc flash có dữ liệu lạ.
  */
int CommIdentity_ReserveBoot(uint32_t *boot)
{
    const uint32_t pages[2] = {ID_PAGE0, ID_PAGE1};
    uint32_t page, slot, address, value;
    uint32_t highest = 0, active = 0, free_slot = ID_SLOTS;
    uint32_t non_blank = 0, dirty_boot1 = 0;
    int virgin = 1;
    int ok;
    if (boot == 0) { return 0; }
    /* Bước 1: quét cả 2 trang để tìm boot ID lớn nhất hợp lệ */
    for (page = 0; page < 2; ++page) {
        for (slot = 0; slot < ID_SLOTS; ++slot) {
            address = pages[page] + slot * ID_STRIDE;
            if (READ32(address) != 0xFFFFFFFFUL || READ32(address + 4) != 0xFFFFFFFFUL ||
                READ32(address + 8) != 0xFFFFFFFFUL) {
                virgin = 0;
                non_blank++;
                /* Nhận ra ô ghi dở của chính lần khởi động đầu tiên (mất điện giữa chừng) */
                if (page == 0 && READ16(address + 8) == 0xFFFFU &&
                    (READ32(address) == 1UL || READ32(address) == 0xFFFF0001UL || READ32(address) == 0xFFFFFFFFUL) &&
                    (READ32(address + 4) == ~1UL || READ32(address + 4) == 0xFFFFFFFEUL || READ32(address + 4) == 0xFFFFFFFFUL)) {
                    dirty_boot1++;
                }
            }
            value = READ32(address);
            /* Ô hợp lệ phải có dấu hoàn tất và khớp với bản đảo bit */
            if (READ16(address + 8) == ID_MARKER && value != 0 && value != 0xFFFFFFFFUL &&
                READ32(address + 4) == ~value && value > highest) {
                highest = value;
                active = page;
            }
        }
    }
    /* Có dữ liệu mà không có ô hợp lệ: chỉ đi tiếp nếu đó là ô ghi dở của lần đầu.
       Dữ liệu lạ thì báo lỗi, không tự xóa vì có thể làm trùng boot ID cũ. */
    if (highest == 0 && !virgin) {
        if (non_blank == 0 || non_blank != dirty_boot1 || non_blank >= ID_SLOTS) {
            return 0;
        }
        active = 0;
    } else if (highest >= 0xFFFFFFFEUL) {
        return 0;
    }
    /* Bước 2: tìm ô còn trống trong trang đang dùng */
    for (slot = 0; slot < ID_SLOTS; ++slot) {
        address = pages[active] + slot * ID_STRIDE;
        if (READ32(address) == 0xFFFFFFFFUL && READ32(address + 4) == 0xFFFFFFFFUL &&
            READ32(address + 8) == 0xFFFFFFFFUL) {
            free_slot = slot;
            break;
        }
    }
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    /* Trang đã đầy: xóa trang kia, trang chứa giá trị lớn nhất vẫn được giữ */
    if (free_slot == ID_SLOTS) {
        active ^= 1UL;
        if (FLASH_ErasePage(pages[active]) != FLASH_COMPLETE) {
            FLASH_Lock();
            return 0;
        }
        free_slot = 0;
    }
    /* Bước 3: ghi giá trị mới, dấu hoàn tất ghi sau cùng */
    address = pages[active] + free_slot * ID_STRIDE;
    value = highest + 1UL;
    ok = FLASH_ProgramWord(address, value) == FLASH_COMPLETE &&
         FLASH_ProgramWord(address + 4, ~value) == FLASH_COMPLETE &&
         FLASH_ProgramHalfWord(address + 8, ID_MARKER) == FLASH_COMPLETE;
    FLASH_Lock();
    /* Đọc lại để kiểm tra trước khi cho phép sử dụng */
    if (!ok || READ32(address) != value || READ32(address + 4) != ~value || READ16(address + 8) != ID_MARKER) {
        return 0;
    }
    *boot = value;
    return 1;
}
