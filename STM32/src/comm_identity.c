#include "comm_identity.h"
#include "stm32f10x_flash.h"

#define ID_PAGE0 0x0800F000UL
#define ID_PAGE1 0x0800F400UL
#define ID_STRIDE 12UL
#define ID_SLOTS (1024UL / ID_STRIDE)
#define ID_MARKER 0xA75AU
#define READ32(addr) (*(volatile const uint32_t *)(addr))
#define READ16(addr) (*(volatile const uint16_t *)(addr))

int CommIdentity_ReserveBoot(uint32_t *boot)
{
    const uint32_t pages[2] = {ID_PAGE0, ID_PAGE1};
    uint32_t page, slot, address, value;
    uint32_t highest = 0, active = 0, free_slot = ID_SLOTS;
    uint32_t non_blank = 0, dirty_boot1 = 0;
    int virgin = 1;
    int ok;
    if (boot == 0) { return 0; }
    for (page = 0; page < 2; ++page) {
        for (slot = 0; slot < ID_SLOTS; ++slot) {
            address = pages[page] + slot * ID_STRIDE;
            if (READ32(address) != 0xFFFFFFFFUL || READ32(address + 4) != 0xFFFFFFFFUL ||
                READ32(address + 8) != 0xFFFFFFFFUL) {
                virgin = 0;
                non_blank++;
                if (page == 0 && READ16(address + 8) == 0xFFFFU &&
                    (READ32(address) == 1UL || READ32(address) == 0xFFFF0001UL || READ32(address) == 0xFFFFFFFFUL) &&
                    (READ32(address + 4) == ~1UL || READ32(address + 4) == 0xFFFFFFFEUL || READ32(address + 4) == 0xFFFFFFFFUL)) {
                    dirty_boot1++;
                }
            }
            value = READ32(address);
            if (READ16(address + 8) == ID_MARKER && value != 0 && value != 0xFFFFFFFFUL &&
                READ32(address + 4) == ~value && value > highest) {
                highest = value;
                active = page;
            }
        }
    }
    if (highest == 0 && !virgin) {
        if (non_blank == 0 || non_blank != dirty_boot1 || non_blank >= ID_SLOTS) {
            return 0;
        }
        active = 0;
    } else if (highest >= 0xFFFFFFFEUL) {
        return 0;
    }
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
    if (free_slot == ID_SLOTS) {
        active ^= 1UL;
        if (FLASH_ErasePage(pages[active]) != FLASH_COMPLETE) {
            FLASH_Lock();
            return 0;
        }
        free_slot = 0;
    }
    address = pages[active] + free_slot * ID_STRIDE;
    value = highest + 1UL;
    ok = FLASH_ProgramWord(address, value) == FLASH_COMPLETE &&
         FLASH_ProgramWord(address + 4, ~value) == FLASH_COMPLETE &&
         FLASH_ProgramHalfWord(address + 8, ID_MARKER) == FLASH_COMPLETE;
    FLASH_Lock();
    if (!ok || READ32(address) != value || READ32(address + 4) != ~value || READ16(address + 8) != ID_MARKER) {
        return 0;
    }
    *boot = value;
    return 1;
}
