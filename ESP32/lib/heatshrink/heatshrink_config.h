#ifndef HEATSHRINK_CONFIG_H
#define HEATSHRINK_CONFIG_H

/* heatshrink v0.4.1 (github.com/atomicobject/heatshrink, giay phep ISC trong LICENSE).
 * Chi dung bo GIAI nen cho OTA, cap phat tinh. Tham so phai khop fwsign (edge/src/bin/fwsign.rs)
 * va header goi .sfw (ota.cpp kiem tra lai). */
#define HEATSHRINK_DYNAMIC_ALLOC            0
#define HEATSHRINK_STATIC_INPUT_BUFFER_SIZE 256
#define HEATSHRINK_STATIC_WINDOW_BITS       10
#define HEATSHRINK_STATIC_LOOKAHEAD_BITS    4
#define HEATSHRINK_DEBUGGING_LOGS           0
#define HEATSHRINK_USE_INDEX                0   /* chi bo nen dung */

#endif
