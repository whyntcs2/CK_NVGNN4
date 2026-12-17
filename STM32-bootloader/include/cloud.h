#ifndef CLOUD_H
#define CLOUD_H

#include <stdint.h>

#define CLOUD_STATE_UNKNOWN 0U
#define CLOUD_STATE_OK      1U
#define CLOUD_STATE_ERROR   2U

#define NAMES_MAX           32U

typedef struct {
    uint8_t  type;
    uint8_t  len;
    uint8_t  data[192];
} CloudMsg;

int     cloud_init(void);

int     cloud_take_cmd(CloudMsg *out);
void    cloud_put_up(uint8_t type, const uint8_t *data, uint16_t len);
uint8_t cloud_state(void);

int     cloud_take_name(CloudMsg *out, uint32_t ulStmBoot);
void    cloud_resend_names(void);
int     cloud_users_info(uint16_t *pusCount, uint32_t *pulAgeSec);

#endif
