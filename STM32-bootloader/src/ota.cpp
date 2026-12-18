#include <Arduino.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <Preferences.h>
#include "ota.h"
#include "config.h"
#include "stm32_boot.h"
#include "stm32_link.h"
#include "comm_protocol.h"
#include "cloud.h"
#include "net.h"
#include "log_store.h"
#include "fw_pubkey.h"
extern "C" {
#include "heatshrink_decoder.h"
}
#include "mbedtls/ecdsa.h"
#include "mbedtls/sha256.h"

#define OTA_TASK_STACK      4096U
#define OTA_SCREEN_HOLD_MS  15000UL
#define MSG_MAX             160U
#define PKG_SIGNED          52U
#define PKG_HDR             (PKG_SIGNED + 64U)
#define PKG_MAX             (PKG_HDR + STM_APP_BYTES * 9UL / 8UL + 64UL)
#define OTA_PKG_FILE        "/ota.sfw"
#define OTA_BIN_FILE        "/ota.bin"

static WebServer         xServer(80);
static Preferences       xPrefs;
static SemaphoreHandle_t xOtaMux = NULL;

static volatile uint8_t  ucState = OTA_ST_IDLE;
static volatile uint8_t  ucPercent = 0;
static char              cStage[24] = "";
static char              cMsg[MSG_MAX] = "San sang";

static File              xPkgFile;
static uint32_t          ulPkgLen = 0;
static uint32_t          ulImageLen = 0;
static uint32_t          ulMinVer = 0;
static uint32_t          ulPendingVer = 0;
static uint32_t          ulSigUs = 0;
static volatile uint32_t ulFlashMs = 0;
static uint8_t           ucUploadErr = 0;
static uint16_t          usOtaSeq = 0;
static uint32_t          ulStateSince = 0;
static volatile int      iFlashResult = BOOT_OK;
static volatile uint8_t  ucFlashEnded = 0;

static void prvPage(void);
static void prvStatus(void);
static void prvUploadDone(void);
static void prvUploadChunk(void);
static int  prvAuth(void);
static void prvReqAuth(void);
static void prvSaveMinVer(uint32_t ulVer);
static int  prvOpenPackage(uint8_t ucVec[8], uint32_t *pulCrcOut, char *pcWhy, size_t uxCap);
static int  prvVerifySig(const uint8_t *pucHash, const uint8_t *pucSig);
static int  prvCheckImage(const uint8_t ucVec[8], uint32_t ulLen, char *pcWhy, size_t uxCap);
static void prvStartFlash(void);
static void vTaskFlash(void *pvParameters);
static void prvProgress(uint8_t ucPct, const char *pcStage);
static void prvSetState(uint8_t ucNew, const char *pcStage, const char *pcMsg);
static void prvFreeImage(void);

static const char cPageHtml[] =
"<!DOCTYPE html><html lang='vi'><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>Nạp firmware khóa cửa</title><style>"
"body{font-family:sans-serif;max-width:520px;margin:30px auto;padding:0 16px;color:#222}"
"h2{font-weight:500}.box{border:1px solid #ccc;border-radius:8px;padding:16px;margin:12px 0}"
"button{padding:8px 18px;font-size:15px}progress{width:100%;height:18px}"
"#msg{margin-top:10px;white-space:pre-wrap}.ok{color:#2a7a2a}.err{color:#b22}"
"</style></head><body><h2>Nạp firmware STM32 qua WiFi</h2>"
"<div class='box'>Firmware STM32 đang chạy: <b id='ver'>?</b><br>"
"Chọn gói <b>.sfw</b> (firmware đã nén + ký bằng fwsign). Gói sai chữ ký hoặc cũ hơn firmware đang chạy bị từ chối. "
"Khóa phải đang ở màn quét vân tay.</div>"
"<div class='box'>Bảng tên (mã hóa, do Edge gửi qua MQTT): <b id='un'>?</b></div>"
"<div class='box'><input type='file' id='f' accept='.sfw'> <button onclick='up()'>Nạp</button>"
"<p><label><input type='checkbox' id='rescue'> Nạp cứu hộ (khi STM32 không phản hồi)</label></p>"
"<p><progress id='p' max='100' value='0'></progress></p><div id='msg'></div></div>"
"<script>"
"var busy=0;"
"function show(t,c){var m=document.getElementById('msg');m.textContent=t;m.className=c||'';}"
"function up(){var f=document.getElementById('f').files[0];"
"if(!f){show('Chưa chọn file','err');return;}"
"var x=new XMLHttpRequest(),d=new FormData();d.append('fw',f,f.name);"
"var u='/api/firmware'+(document.getElementById('rescue').checked?'?rescue=1':'');"
"x.upload.onprogress=function(e){if(e.lengthComputable){document.getElementById('p').value=e.loaded*20/e.total;"
"show('Đang tải lên '+Math.round(e.loaded*100/e.total)+'%');}};"
"x.onload=function(){if(x.status==200){busy=1;poll();}else{show(x.responseText||('Lỗi '+x.status),'err');}};"
"x.onerror=function(){show('Mất kết nối tới ESP32','err');};"
"x.open('POST',u);x.send(d);}"
"function info(s){document.getElementById('ver').textContent=s.ver?('v'+s.ver):'chưa thấy STM32';"
"document.getElementById('un').textContent=(s.ua<0)?'chưa nhận':(s.un+' người, nhận từ Edge '+s.ua+' giây trước');}"
"function poll(){fetch('/api/status').then(function(r){return r.json();}).then(function(s){"
"document.getElementById('ver').textContent=s.ver?('v'+s.ver):'chưa thấy STM32';"
"if(s.st==1||s.st==2){document.getElementById('p').value=20+s.pct*0.8;show(s.msg);}"
"else if(s.st==3){document.getElementById('p').value=100;show(s.msg,'ok');busy=0;}"
"else if(s.st==4){show(s.msg,'err');busy=0;}"
"if(busy)setTimeout(poll,500);}).catch(function(){if(busy)setTimeout(poll,1000);});}"
"busy=0;fetch('/api/status').then(function(r){return r.json();}).then(function(s){info(s);"
"if(s.st==1||s.st==2){busy=1;poll();}});"
"</script></body></html>";

void ota_init(void)
{
    xOtaMux = xSemaphoreCreateMutex();
    if (xPrefs.begin("ota", false)) {
        ulMinVer = xPrefs.getULong("min_ver", 0U);
    }
    LittleFS.remove(OTA_PKG_FILE);
    LittleFS.remove(OTA_BIN_FILE);
    xServer.on("/", HTTP_GET, prvPage);
    xServer.on("/api/status", HTTP_GET, prvStatus);
    xServer.on("/api/firmware", HTTP_POST, prvUploadDone, prvUploadChunk);
    xServer.begin();
    Serial.printf("[OTA] Web server cong 80 da bat (min_ver v%lu)\n", (unsigned long)ulMinVer);
}

uint8_t ota_uart_busy(void)
{
    return (ucState == OTA_ST_FLASHING) ? 1U : 0U;
}

int ota_screen(char *pcStageOut, size_t uxCap, uint8_t *pucPct)
{
    if (ucState == OTA_ST_IDLE) {
        return 0;
    }
    if ((ucState == OTA_ST_DONE || ucState == OTA_ST_FAIL) &&
        millis() - ulStateSince >= OTA_SCREEN_HOLD_MS) {
        return 0;
    }
    if (xOtaMux != NULL) { xSemaphoreTake(xOtaMux, portMAX_DELAY); }
    strncpy(pcStageOut, cStage, uxCap - 1U);
    pcStageOut[uxCap - 1U] = '\0';
    *pucPct = ucPercent;
    if (xOtaMux != NULL) { xSemaphoreGive(xOtaMux); }
    return 1;
}

void ota_poll(void)
{
    uint8_t  ucType;
    uint16_t usSeq;
    uint32_t ulLive = link_stm32_version();

    if (ulLive > ulMinVer) {
        prvSaveMinVer(ulLive);
    }
    xServer.handleClient();

    switch (ucState) {
    case OTA_ST_HANDSHAKE:
        if (link_take_ota_reply(&ucType, &usSeq) && usSeq == usOtaSeq) {
            if (ucType == COMM_OTA_READY) {
                prvStartFlash();
            } else {
                prvFreeImage();
                prvSetState(OTA_ST_FAIL, "STM32 TU CHOI",
                            "STM32 tu choi: chi nap duoc khi khoa dang o man quet van tay "
                            "(khong o menu, khong dang khoa, khong dang nhap PIN)");
            }
        } else if (millis() - ulStateSince >= OTA_READY_TIMEOUT_MS) {
            link_send_ota_abort(usOtaSeq);
            prvFreeImage();
            prvSetState(OTA_ST_FAIL, "HET THOI GIAN", "STM32 khong tra loi OTA_READY");
        }
        break;

    case OTA_ST_FLASHING:
        if (ucFlashEnded) {
            ucFlashEnded = 0;
            prvFreeImage();
            link_resume();
            if (iFlashResult == BOOT_OK) {
                char cDone[MSG_MAX];
                prvSaveMinVer(ulPendingVer);
                snprintf(cDone, sizeof(cDone), "Nap xong trong %lu ms, STM32 da khoi dong lai firmware moi",
                         (unsigned long)ulFlashMs);
                prvSetState(OTA_ST_DONE, "XONG", cDone);
            } else {
                prvSetState(OTA_ST_FAIL, "LOI NAP", boot_error_text(iFlashResult));
            }
            Serial.printf("[OTA] %s (flash %lu ms)\n", cMsg, (unsigned long)ulFlashMs);
        }
        break;

    default:
        break;
    }
}

static int prvAuth(void)
{
    if (OTA_PASSWORD[0] == '\0') {
        return 0;
    }
    return xServer.authenticate(OTA_USER, OTA_PASSWORD) ? 1 : 0;
}

static void prvReqAuth(void)
{
    xServer.requestAuthentication(DIGEST_AUTH, "Door OTA", "Can dang nhap");
}

static void prvSaveMinVer(uint32_t ulVer)
{
    if (ulVer > ulMinVer) {
        ulMinVer = ulVer;
        xPrefs.putULong("min_ver", ulMinVer);
    }
}

static void prvPage(void)
{
    if (!prvAuth()) {
        prvReqAuth();
        return;
    }
    xServer.send(200, "text/html; charset=utf-8", cPageHtml);
}

static void prvStatus(void)
{
    static char cJson[MSG_MAX + 192];
    char     cCopy[MSG_MAX];
    char     cSafe[MSG_MAX];
    size_t   i;
    uint16_t usUsers = 0;
    uint32_t ulAge = 0;
    long     lAge;

    if (!prvAuth()) {
        prvReqAuth();
        return;
    }
    if (xOtaMux != NULL) { xSemaphoreTake(xOtaMux, portMAX_DELAY); }
    strncpy(cCopy, cMsg, sizeof(cCopy) - 1U);
    cCopy[sizeof(cCopy) - 1U] = '\0';
    if (xOtaMux != NULL) { xSemaphoreGive(xOtaMux); }

    for (i = 0; i < sizeof(cSafe) - 1U && cCopy[i] != '\0'; i++) {
        cSafe[i] = (cCopy[i] == '"' || cCopy[i] == '\\') ? '\'' : cCopy[i];
    }
    cSafe[i] = '\0';
    lAge = cloud_users_info(&usUsers, &ulAge) ? (long)ulAge : -1L;
    snprintf(cJson, sizeof(cJson),
             "{\"st\":%u,\"pct\":%u,\"ver\":%lu,\"un\":%u,\"ua\":%ld,\"wifi\":%u,\"mqtt\":%u,"
             "\"stm32\":%u,\"logs\":%u,\"sig_us\":%lu,\"flash_ms\":%lu,\"msg\":\"%s\"}",
             (unsigned)ucState, (unsigned)ucPercent, (unsigned long)link_stm32_version(),
             (unsigned)usUsers, lAge, (unsigned)net_wifi_ok(), (unsigned)(cloud_state() == CLOUD_STATE_OK),
             (unsigned)link_stm32_alive(), (unsigned)log_store_count(), (unsigned long)ulSigUs,
             (unsigned long)ulFlashMs, cSafe);
    xServer.send(200, "application/json", cJson);
}

static void prvUploadChunk(void)
{
    HTTPUpload &xUp = xServer.upload();

    if (xUp.status == UPLOAD_FILE_START) {
        ucUploadErr = 0;
        ulPkgLen    = 0;
        if (!prvAuth() || ucState == OTA_ST_HANDSHAKE || ucState == OTA_ST_FLASHING) {
            ucUploadErr = 1;
            return;
        }
        prvFreeImage();
        if (LittleFS.totalBytes() - LittleFS.usedBytes() < 8192U) {
            ucUploadErr = 2;
            return;
        }
        xPkgFile = LittleFS.open(OTA_PKG_FILE, "w");
        if (!xPkgFile) {
            ucUploadErr = 2;
            return;
        }
        Serial.printf("[OTA] Nhan file %s\n", xUp.filename.c_str());
    } else if (xUp.status == UPLOAD_FILE_WRITE) {
        if (ucUploadErr == 0U) {
            if (ulPkgLen + xUp.currentSize > PKG_MAX) {
                ucUploadErr = 3;
            } else if (xPkgFile.write(xUp.buf, xUp.currentSize) != xUp.currentSize) {
                ucUploadErr = 2;
            } else {
                ulPkgLen += xUp.currentSize;
            }
        }
    } else if (xUp.status == UPLOAD_FILE_END) {
        if (xPkgFile) {
            xPkgFile.close();
        }
    } else if (xUp.status == UPLOAD_FILE_ABORTED) {
        if (xPkgFile) {
            xPkgFile.close();
        }
        if (ucUploadErr != 1U && ucState != OTA_ST_HANDSHAKE && ucState != OTA_ST_FLASHING) {
            prvFreeImage();
        }
        ucUploadErr = 4;
    }
}

static void prvUploadDone(void)
{
    char     cWhy[128];
    uint8_t  ucVec[8] = {0};
    uint32_t ulCrc = 0;
    uint8_t  ucErr = ucUploadErr;

    ucUploadErr = 0;
    if (xPkgFile) {
        xPkgFile.close();
    }
    if (!prvAuth()) {
        prvReqAuth();
        return;
    }
    if (ucState == OTA_ST_HANDSHAKE || ucState == OTA_ST_FLASHING) {
        xServer.send(409, "text/plain; charset=utf-8", "Đang nạp, chờ xong đã");
        return;
    }
    if (ucErr != 0U || ulPkgLen < PKG_HDR) {
        if (ucErr != 1U) {
            prvFreeImage();
        }
        xServer.send(400, "text/plain; charset=utf-8",
                     (ucErr == 1U) ? "Đang nạp, chờ xong đã" :
                     (ucErr == 2U) ? "ESP32 thiếu bộ nhớ flash" :
                     (ucErr == 3U) ? "Gói quá lớn" :
                     (ucErr == 4U) ? "Tải lên bị ngắt" : "Chưa nhận được gói .sfw");
        return;
    }
    if (!prvOpenPackage(ucVec, &ulCrc, cWhy, sizeof(cWhy)) ||
        !prvCheckImage(ucVec, ulImageLen, cWhy, sizeof(cWhy))) {
        prvFreeImage();
        xServer.send(400, "text/plain; charset=utf-8", cWhy);
        return;
    }
    Serial.printf("[OTA] File hop le: %lu byte, CRC32 %08lx\n", (unsigned long)ulImageLen, (unsigned long)ulCrc);

    if (link_stm32_alive()) {
        usOtaSeq = link_send_ota_prepare(ulImageLen, ulCrc);
        prvSetState(OTA_ST_HANDSHAKE, "HOI STM32", "Dang hoi STM32 (dong cua, dung quet van tay)...");
    } else if (xServer.arg("rescue") == "1") {
        Serial.println("[OTA] Khong thay STM32 -> nap cuu ho theo xac nhan nguoi dung");
        prvStartFlash();
    } else {
        prvFreeImage();
        xServer.send(409, "text/plain; charset=utf-8",
                     "Không thấy STM32. Kiểm tra dây UART hoặc tích chọn 'Nạp cứu hộ'");
        return;
    }
    xServer.send(200, "text/plain; charset=utf-8", "OK");
}

static int prvOpenPackage(uint8_t ucVec[8], uint32_t *pulCrcOut, char *pcWhy, size_t uxCap)
{
    static heatshrink_decoder xHsd;
    static uint8_t ucIn[256];
    static uint8_t ucOut[256];
    uint8_t  ucHdr[PKG_HDR];
    uint8_t  ucHash[32];
    uint32_t ulVer, ulRaw, ulFloor;
    uint32_t ulCrc = 0xFFFFFFFFUL;
    size_t   uxInLeft, uxBufOff = 0U, uxBufLen = 0U, uxOut = 0U, k;
    HSD_poll_res ePoll = HSDR_POLL_EMPTY;
    int      iSigOk, iWriteOk = 1, iShaOk;
    File     xInFile, xBinFile;
    mbedtls_sha256_context xSha;

    xInFile = LittleFS.open(OTA_PKG_FILE, "r");
    if (!xInFile || xInFile.read(ucHdr, PKG_HDR) != PKG_HDR || memcmp(ucHdr, "DLFW", 4) != 0) {
        if (xInFile) { xInFile.close(); }
        snprintf(pcWhy, uxCap, "Không phải gói .sfw (tạo bằng: fwsign sign ...)");
        return 0;
    }
    ulVer = (uint32_t)Comm_GetLe(ucHdr + 8, 4);
    ulRaw = (uint32_t)Comm_GetLe(ucHdr + 12, 4);
    if (ucHdr[4] != 1U || ucHdr[5] != HEATSHRINK_STATIC_WINDOW_BITS ||
        ucHdr[6] != HEATSHRINK_STATIC_LOOKAHEAD_BITS || ulRaw < 8U || ulRaw > STM_APP_BYTES ||
        Comm_GetLe(ucHdr + 16, 4) != ulPkgLen - PKG_HDR) {
        xInFile.close();
        snprintf(pcWhy, uxCap, "Gói .sfw sai định dạng / kích thước");
        return 0;
    }

    ulSigUs = micros();
    iSigOk  = mbedtls_sha256(ucHdr, PKG_SIGNED, ucHash, 0) == 0 && prvVerifySig(ucHash, ucHdr + PKG_SIGNED);
    ulSigUs = micros() - ulSigUs;
    Serial.printf("[OTA] Kiem tra chu ky ECDSA P-256: %s, %lu us\n", iSigOk ? "DUNG" : "SAI", (unsigned long)ulSigUs);
    if (!iSigOk) {
        xInFile.close();
        snprintf(pcWhy, uxCap, "Chữ ký không hợp lệ: gói không do khóa ký của nhóm tạo, hoặc đã bị sửa");
        return 0;
    }

    ulFloor = link_stm32_version();
    if (ulMinVer > ulFloor) {
        ulFloor = ulMinVer;
    }
    if (ulFloor != 0U && ulVer < ulFloor) {
        xInFile.close();
        snprintf(pcWhy, uxCap, "Chặn hạ cấp: gói v%lu cũ hơn mức cho phép v%lu",
                 (unsigned long)ulVer, (unsigned long)ulFloor);
        return 0;
    }
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < ulRaw + 4096UL) {
        xInFile.close();
        snprintf(pcWhy, uxCap, "ESP32 thiếu bộ nhớ flash để giải nén");
        return 0;
    }

    xBinFile = LittleFS.open(OTA_BIN_FILE, "w");
    if (!xBinFile) {
        xInFile.close();
        snprintf(pcWhy, uxCap, "Không tạo được file tạm /ota.bin");
        return 0;
    }

    mbedtls_sha256_init(&xSha);
    iShaOk = (mbedtls_sha256_starts(&xSha, 0) == 0);
    heatshrink_decoder_reset(&xHsd);
    uxInLeft = ulPkgLen - PKG_HDR;

    while ((uxInLeft > 0U || uxBufOff < uxBufLen) && (int)ePoll >= 0 && uxOut <= ulRaw && iWriteOk) {
        size_t uxPrevOut = uxOut;
        if (uxBufOff == uxBufLen && uxInLeft > 0U) {
            size_t uxWant = (uxInLeft < sizeof(ucIn)) ? uxInLeft : sizeof(ucIn);
            uxBufLen = xInFile.read(ucIn, uxWant);
            uxBufOff = 0U;
            if (uxBufLen == 0U) {
                iWriteOk = 0;
                break;
            }
            uxInLeft -= uxBufLen;
        }
        if (heatshrink_decoder_sink(&xHsd, ucIn + uxBufOff, uxBufLen - uxBufOff, &k) < 0) {
            iWriteOk = 0;
            break;
        }
        uxBufOff += k;
        do {
            size_t uxCapOut = (ulRaw + 1UL - uxOut < sizeof(ucOut)) ? (size_t)(ulRaw + 1UL - uxOut) : sizeof(ucOut);
            if (uxCapOut == 0U) {
                break;
            }
            ePoll = heatshrink_decoder_poll(&xHsd, ucOut, uxCapOut, &k);
            if (k > 0U) {
                if (uxOut + k > ulRaw) {
                    uxOut += k;
                    break;
                }
                for (size_t j = 0U; j < k; j++) {
                    if (uxOut + j < 8U) {
                        ucVec[uxOut + j] = ucOut[j];
                    }
                }
                if (xBinFile.write(ucOut, k) != k) {
                    iWriteOk = 0;
                    break;
                }
                iShaOk = iShaOk && (mbedtls_sha256_update(&xSha, ucOut, k) == 0);
                ulCrc  = Comm_Crc32Update(ulCrc, ucOut, k);
                uxOut += k;
            }
        } while (ePoll == HSDR_POLL_MORE && uxOut <= ulRaw && iWriteOk);

        if (k == 0U && uxOut == uxPrevOut && uxBufOff < uxBufLen) {
            iWriteOk = 0;
            break;
        }
    }

    iShaOk = iShaOk && (mbedtls_sha256_finish(&xSha, ucHash) == 0);
    mbedtls_sha256_free(&xSha);
    xInFile.close();
    LittleFS.remove(OTA_PKG_FILE);
    ulPkgLen = 0;

    if (!iWriteOk || uxInLeft != 0U || uxBufOff != uxBufLen || (int)ePoll < 0 || uxOut != ulRaw ||
        heatshrink_decoder_finish(&xHsd) != HSDR_FINISH_DONE ||
        !iShaOk || memcmp(ucHash, ucHdr + 20, 32) != 0) {
        xBinFile.close();
        snprintf(pcWhy, uxCap, "Giải nén lỗi hoặc firmware sai SHA-256");
        return 0;
    }

    ulImageLen = ulRaw;
    while ((ulImageLen & 3U) != 0U) {
        uint8_t ucPad = 0xFFU;
        if (xBinFile.write(&ucPad, 1) != 1) {
            xBinFile.close();
            snprintf(pcWhy, uxCap, "Lỗi ghi đệm file /ota.bin");
            return 0;
        }
        ulCrc = Comm_Crc32Update(ulCrc, &ucPad, 1);
        ulImageLen++;
    }
    xBinFile.close();
    *pulCrcOut   = ~ulCrc;
    ulPendingVer = ulVer;
    Serial.printf("[OTA] Goi hop le: chu ky dung, firmware v%lu, %lu byte nen -> %lu byte\n",
                  (unsigned long)ulVer, (unsigned long)(Comm_GetLe(ucHdr + 16, 4)), (unsigned long)ulRaw);
    return 1;
}

static int prvVerifySig(const uint8_t *pucHash, const uint8_t *pucSig)
{
    mbedtls_ecp_group xGrp;
    mbedtls_ecp_point xQ;
    mbedtls_mpi       xR, xS;
    int               ok;

    mbedtls_ecp_group_init(&xGrp);
    mbedtls_ecp_point_init(&xQ);
    mbedtls_mpi_init(&xR);
    mbedtls_mpi_init(&xS);
    ok = mbedtls_ecp_group_load(&xGrp, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
         mbedtls_ecp_point_read_binary(&xGrp, &xQ, FW_PUBKEY, sizeof(FW_PUBKEY)) == 0 &&
         mbedtls_mpi_read_binary(&xR, pucSig, 32) == 0 &&
         mbedtls_mpi_read_binary(&xS, pucSig + 32, 32) == 0 &&
         mbedtls_ecdsa_verify(&xGrp, pucHash, 32, &xQ, &xR, &xS) == 0;
    mbedtls_mpi_free(&xS);
    mbedtls_mpi_free(&xR);
    mbedtls_ecp_point_free(&xQ);
    mbedtls_ecp_group_free(&xGrp);
    return ok;
}

static int prvCheckImage(const uint8_t ucVec[8], uint32_t ulLen, char *pcWhy, size_t uxCap)
{
    uint32_t ulSp, ulReset;

    if (ulLen < 8U) {
        snprintf(pcWhy, uxCap, "File quá nhỏ");
        return 0;
    }
    if (ucVec[0] == ':') {
        snprintf(pcWhy, uxCap, "Đây là file .hex, cần file .bin");
        return 0;
    }
    ulSp    = (uint32_t)Comm_GetLe(ucVec, 4);
    ulReset = (uint32_t)Comm_GetLe(ucVec + 4, 4);
    if (ulSp < 0x20000000UL || ulSp > 0x20005000UL ||
        ulReset < 0x08000000UL || ulReset >= 0x08000000UL + STM_APP_BYTES || (ulReset & 1UL) == 0UL) {
        snprintf(pcWhy, uxCap, "Không phải firmware STM32F103 (SP %08lx, Reset %08lx)",
                 (unsigned long)ulSp, (unsigned long)ulReset);
        return 0;
    }
    return 1;
}

static void prvStartFlash(void)
{
    link_suspend();
    ucFlashEnded = 0;
    prvSetState(OTA_ST_FLASHING, "VAO BOOTLOADER", "Dang nap...");
    if (xTaskCreate(vTaskFlash, "stm32boot", OTA_TASK_STACK, NULL, 2, NULL) != pdPASS) {
        link_resume();
        prvFreeImage();
        prvSetState(OTA_ST_FAIL, "LOI", "Khong tao duoc task nap");
    }
}

static void vTaskFlash(void *pvParameters)
{
    uint32_t ulStart = millis();

    (void)pvParameters;
    iFlashResult = boot_flash(OTA_BIN_FILE, ulImageLen, prvProgress);
    ulFlashMs = millis() - ulStart;
    ucFlashEnded = 1;
    vTaskDelete(NULL);
}

static void prvProgress(uint8_t ucPct, const char *pcStage)
{
    char cLocalMsg[MSG_MAX];

    snprintf(cLocalMsg, sizeof(cLocalMsg), "%s %u%%", pcStage, (unsigned)ucPct);
    if (xOtaMux != NULL) { xSemaphoreTake(xOtaMux, portMAX_DELAY); }
    ucPercent = ucPct;
    strncpy(cStage, pcStage, sizeof(cStage) - 1U);
    cStage[sizeof(cStage) - 1U] = '\0';
    strncpy(cMsg, cLocalMsg, sizeof(cMsg) - 1U);
    cMsg[sizeof(cMsg) - 1U] = '\0';
    if (xOtaMux != NULL) { xSemaphoreGive(xOtaMux); }
}

static void prvSetState(uint8_t ucNew, const char *pcStage, const char *pcMsg)
{
    char cLocalMsg[MSG_MAX];

    if (pcMsg != cMsg) {
        snprintf(cLocalMsg, sizeof(cLocalMsg), "%s", pcMsg);
    }
    if (xOtaMux != NULL) { xSemaphoreTake(xOtaMux, portMAX_DELAY); }
    if (pcMsg != cMsg) {
        strncpy(cMsg, cLocalMsg, sizeof(cMsg) - 1U);
        cMsg[sizeof(cMsg) - 1U] = '\0';
    }
    strncpy(cStage, pcStage, sizeof(cStage) - 1U);
    cStage[sizeof(cStage) - 1U] = '\0';
    if (ucNew == OTA_ST_HANDSHAKE || ucNew == OTA_ST_FLASHING) {
        ucPercent = 0;
    }
    ulStateSince = millis();
    ucState = ucNew;
    if (xOtaMux != NULL) { xSemaphoreGive(xOtaMux); }
}

static void prvFreeImage(void)
{
    if (xPkgFile) {
        xPkgFile.close();
    }
    LittleFS.remove(OTA_PKG_FILE);
    LittleFS.remove(OTA_BIN_FILE);
    ulPkgLen   = 0;
    ulImageLen = 0;
}
