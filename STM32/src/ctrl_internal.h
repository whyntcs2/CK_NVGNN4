/**
  ******************************************************************************
  * @file    ctrl_internal.h
  * @brief   Khai báo dùng chung giữa 3 file của task điều khiển:
  *            task_control.c (logic chính), ctrl_menu.c (menu quản lý), ctrl_ui.c (hiển thị).
  *          Các file khác không được include file này.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef CTRL_INTERNAL_H
#define CTRL_INTERNAL_H

/* Includes ------------------------------------------------------------------*/
#include "task_control.h"
#include "task.h"
#include "task_as608.h"
#include "task_keypad.h"
#include "task_servo.h"
#include "task_buzzer.h"
#include "task_oled.h"
#include "flash_store.h"
#include "task_comm.h"
#include "comm_config.h"
#ifdef COMM_BENCH
#include "comm_bench.h"
#endif
#include "comm_key.h"

/* Private define ------------------------------------------------------------*/
#define CTRL_TASK_STACK         256   /*!< Stack của task, đơn vị word (4 byte) */
#define CTRL_OLED_WAIT_MS       100U  /*!< Thời gian chờ tối đa khi hàng đợi OLED đầy */
#define CTRL_CMD_WAIT_MS        500U  /*!< Thời gian chờ tối đa khi hàng đợi lệnh đầy */
#define CTRL_WDT_WAKE_MS        1000U /*!< Thức dậy ít nhất 1 lần mỗi giây để báo còn sống */
#define CTRL_MSG_MS             3000U /*!< Thời gian hiện thông báo tạm */

#define CTRL_MAX_FINGER_FAIL    3U                  /*!< Sai vân tay 3 lần: chuyển sang nhập PIN */
#define CTRL_MAX_PIN_FAIL       3U                  /*!< Sai PIN 3 lần: khóa tạm */
#define CTRL_PIN_LEN            FLASH_STORE_PIN_LEN /*!< Số phím của 1 PIN */
#define CTRL_PIN_IDLE_MS        30000U              /*!< Nhập PIN mà không bấm phím: về màn quét vân tay */
#define CTRL_RESUME_MS          30000U              /*!< Mở cửa bằng PIN xong bao lâu thì quét vân tay lại */

#define CTRL_KEY_CLEAR          'C' /*!< Xóa PIN đang gõ */
#define CTRL_KEY_PIN            '*' /*!< Chuyển từ quét vân tay sang nhập PIN */

#define CTRL_LOCK_MS            300000UL /*!< Thời gian khóa tạm: 5 phút */
#define CTRL_MAX_ADMIN_FAIL     3U       /*!< Sai PIN admin 3 lần khi đang khóa: đếm lại từ đầu */

#define CTRL_MENU_IDLE_MS       30000U /*!< Ở menu mà không bấm phím: tự thoát */
#define CTRL_LIST_ROWS          3U     /*!< Số ID hiện cùng lúc trong danh sách */
#define CTRL_KEY_OK             '#'    /*!< Xác nhận */
#define CTRL_KEY_BACK           'B'    /*!< Quay lại / hủy */
#define CTRL_KEY_UP             'A'    /*!< Danh sách: lên */
#define CTRL_KEY_DOWN           'B'    /*!< Danh sách: xuống (trùng phím B nên ở đây C là quay lại) */

#define CTRL_REMOTE_MS          5000UL /*!< Thời gian chờ AS608 làm xong lệnh xóa từ xa */

/* Cách xác thực ghi trong log (method) */
#define LOG_M_FINGER            1U      /*!< Vân tay */
#define LOG_M_PIN               2U      /*!< PIN, gồm cả PIN admin */
#define LOG_M_SYSTEM            3U      /*!< Sự kiện hệ thống */
/* Kết quả ghi trong log (result) */
#define LOG_RES_FAIL            0U      /*!< Sai */
#define LOG_RES_OK              1U      /*!< Đúng / thành công */
#define LOG_RES_WARN            2U      /*!< Cảnh báo */
/* Lệnh đối với cửa ghi trong log (door) */
#define LOG_DOOR_CLOSED         0U      /*!< Đóng / không mở */
#define LOG_DOOR_OPEN           1U      /*!< Mở */
#define LOG_USER_NONE           0xFFFFU /*!< Không xác định được người */

/* Mã lý do ghi trong log (reason) */
#define LOG_R_OPEN              0U  /*!< Mở cửa thành công */
#define LOG_R_FINGER_FAIL       1U  /*!< Vân tay không khớp */
#define LOG_R_PIN_FAIL          2U  /*!< Sai PIN */
#define LOG_R_TO_PIN            3U  /*!< Sai vân tay 3 lần, chuyển sang nhập PIN */
#define LOG_R_LOCK              4U  /*!< Bắt đầu khóa tạm */
#define LOG_R_LOCK_RESTART      5U  /*!< Sai PIN admin 3 lần, khóa lại từ đầu */
#define LOG_R_LOCK_BOOT         6U  /*!< Khởi động khi chưa hết khóa, khóa tiếp */
#define LOG_R_ADMIN_UNLOCK      7U  /*!< Admin mở khóa sớm */
#define LOG_R_LOCK_TIMEOUT      8U  /*!< Hết thời gian, tự mở khóa */
#define LOG_R_ADMIN_FAIL        9U  /*!< Sai PIN admin */
#define LOG_R_ADD               10U /*!< Thêm người */
#define LOG_R_DELETE            11U /*!< Xóa người */
#define LOG_R_REENROLL          12U /*!< Đăng ký lại vân tay */
#define LOG_R_CHANGE_PIN        13U /*!< Đổi PIN */
#define LOG_R_BOOT              14U /*!< Hệ thống khởi động */
#define LOG_R_REMOTE_OPEN       15U /*!< Mở cửa từ xa */
#define LOG_R_REMOTE_DELETE     16U /*!< Xóa người từ xa (vân tay và PIN) */
#define LOG_R_REMOTE_FINGER     17U /*!< Xóa vân tay từ xa, giữ PIN */

/* Private typedef -----------------------------------------------------------*/
/**
  * @brief  Trạng thái của task điều khiển
  */
typedef enum {
    /* Các trạng thái menu phải nằm sau cùng, xem xCtrlIsMenuState() */
    CTRL_STATE_SCAN = 0,     /*!< Mặc định: quét vân tay */
    CTRL_STATE_PIN,          /*!< Nhập PIN, vân tay tạm dừng */
    CTRL_STATE_WAIT_RESUME,  /*!< Vừa mở cửa bằng PIN, chờ quét vân tay lại */
    CTRL_STATE_LOCKED,       /*!< Đang khóa tạm, chỉ nhận PIN admin */
    CTRL_STATE_OTA,          /*!< Đang cập nhật firmware, không nhận phím */
    CTRL_STATE_MENU_AUTH,    /*!< Menu: nhập PIN admin */
    CTRL_STATE_MENU_MAIN,    /*!< Menu: chọn mục */
    CTRL_STATE_MENU_LIST,    /*!< Menu: chọn ID trong danh sách */
    CTRL_STATE_MENU_CONFIRM, /*!< Menu: xác nhận xóa */
    CTRL_STATE_MENU_PIN,     /*!< Menu: nhập PIN mới */
    CTRL_STATE_MENU_BUSY     /*!< Menu: chờ AS608 làm xong */
} Ctrl_State;

/**
  * @brief  Mục menu đang thực hiện
  */
typedef enum {
    CTRL_ITEM_NONE = 0,   /*!< Không có */
    CTRL_ITEM_ADD,        /*!< Thêm người: đăng ký vân tay rồi đặt PIN */
    CTRL_ITEM_DELETE,     /*!< Xóa người: vân tay và PIN */
    CTRL_ITEM_REENROLL,   /*!< Đăng ký lại vân tay, giữ ID và PIN */
    CTRL_ITEM_LOOKUP,     /*!< Tra vân tay thuộc ID nào */
    CTRL_ITEM_CHANGE_PIN, /*!< Đổi PIN */
    CTRL_ITEM_UNDO_ADD    /*!< Hủy thêm người: đang xóa vân tay vừa đăng ký */
} Ctrl_MenuItem;

/**
  * @brief  Toàn bộ dữ liệu của task điều khiển, chỉ task này được đọc / ghi
  */
typedef struct {
    Ctrl_State    eState;                                          /*!< Trạng thái hiện tại */
    uint8_t       ucFingerFail;                                    /*!< Số lần sai vân tay liên tiếp */
    uint8_t       ucPinFail;                                       /*!< Số lần sai PIN liên tiếp, có lưu flash */
    char          cPinBuf[CTRL_PIN_LEN + 1];                       /*!< Các phím đang gõ */
    uint8_t       ucPinLen;                                        /*!< Số phím đã gõ */
    TickType_t    xStateSince;                                     /*!< Mốc tính thời gian chờ của trạng thái */
    BaseType_t    xRedrawPending;                                  /*!< pdTRUE: đang hiện thông báo tạm */
    TickType_t    xRedrawSince;                                    /*!< Lúc bắt đầu hiện thông báo tạm */
    uint8_t       ucAdminFail;                                     /*!< Số lần sai PIN admin khi đang khóa */
    TickType_t    xLockSince;                                      /*!< Lúc bắt đầu khóa tạm */
    uint16_t      usLockShownSec;                                  /*!< Số giây đang hiện, 0xFFFF: phải vẽ lại */
    char          cPins[FLASH_STORE_MAX_PIN][FLASH_STORE_PIN_LEN]; /*!< Bản sao bảng PIN trong RAM */
    uint8_t       ucSensorOk;                                      /*!< 0: AS608 lỗi, 1: tốt, 2: chưa biết */
    uint16_t      usSensorCount;                                   /*!< Số mẫu vân tay trong AS608 */
    uint8_t       ucLink;                                          /*!< 1: có kết nối với ESP32 */
    uint8_t       ucWifi;                                          /*!< 1: ESP32 có WiFi */
    Ctrl_MenuItem eMenuItem;                                       /*!< Mục menu đang làm */
    uint16_t      usMenuId;                                        /*!< ID đang thao tác */
    BaseType_t    xWaitIndex;                                      /*!< pdTRUE: đang chờ danh sách ID */
    uint16_t      usListCount;                                     /*!< Số ID trong danh sách */
    uint16_t      usListPos;                                       /*!< Vị trí đang chọn, tính từ 0 */
    uint16_t      usListTop;                                       /*!< Vị trí của dòng đầu đang hiện */
    TickType_t    xDoorUntil;                                      /*!< Lúc servo tự đóng cửa */
    uint8_t       ucDoorOpen;                                      /*!< 1: cửa đang mở */
    uint8_t       ucRemoteCmd;                                     /*!< Lệnh xóa từ xa đang chờ AS608, 0: không có */
    uint16_t      usRemoteId;                                      /*!< ID của lệnh xóa từ xa */
    uint32_t      ulRemoteCounter;                                 /*!< Số thứ tự của lệnh, dùng để trả kết quả */
    TickType_t    xRemoteSince;                                    /*!< Lúc bắt đầu lệnh xóa từ xa */
    uint8_t       ucRemoteLate;                                    /*!< Lệnh đã quá hạn nhưng AS608 vẫn có thể trả lời */
} Ctrl_Context;

/* Private variables ---------------------------------------------------------*/
extern Ctrl_Context xCtrl;

/* Private function prototypes -----------------------------------------------*/
/* task_control.c */
void       vCtrlLog(uint16_t usUser, uint8_t ucMethod, uint8_t ucResult, uint8_t ucDoor, uint8_t ucReason);
void       vCtrlBackToScan(void);
void       vCtrlEnterLock(uint8_t ucReason);
BaseType_t xCtrlFindPin(const char *pcPin, uint16_t *pusId);
BaseType_t xCtrlClearPin(uint16_t usId);
TickType_t xCtrlTicksLeft(TickType_t xSince, uint32_t ulMs, TickType_t xNow);
uint16_t   usCtrlLockSecondsLeft(void);

/* ctrl_menu.c */
BaseType_t xCtrlIsMenuState(void);
void       vCtrlEnterMenu(void);
void       vCtrlExitMenu(void);
void       vCtrlMenuMain(void);
void       vCtrlHandleMenuKey(char cKey);
void       vCtrlHandleMenuEvent(const AS608_Event *pxEvent);
void       vCtrlMenuDone(void);
BaseType_t xCtrlListIdAt(uint16_t usOrder, uint16_t *pusId);

/* ctrl_ui.c */
void       vCtrlLine(uint8_t ucLine, const char *pcText);
void       vCtrlLineNumber(uint8_t ucLine, const char *pcPrefix, uint16_t usNumber, const char *pcSuffix);
void       vCtrlShowMask(uint8_t ucLine, const char *pcPrefix, uint8_t ucLen);
uint8_t    ucCtrlAppendText(char *pcBuf, uint8_t ucLen, const char *pcText);
uint8_t    ucCtrlAppendNumber(char *pcBuf, uint8_t ucLen, uint16_t usNumber);
void       vCtrlShowStatus(void);
void       vCtrlShowWho(uint8_t ucLine, uint16_t usId);
void       vCtrlShowState(void);
void       vCtrlShowTemp(void);
void       vCtrlShowLock(void);
void       vCtrlShowCountdown(uint16_t usSeconds);
void       vCtrlShowResumeLeft(void);
void       vCtrlShowPinEntry(void);
void       vCtrlShowMenu(void);
void       vCtrlShowList(void);
void       vCtrlShowDiag(void);
#ifdef COMM_BENCH
void       vCtrlShowBench(void);
#endif

#endif /* CTRL_INTERNAL_H */
