/*
 * front.h
 */

#ifndef SRC_FRONT_H_
#define SRC_FRONT_H_

#include <stdint.h>
#include <stdbool.h>

typedef struct __attribute__((packed)) {
    uint32_t vfo_hz;
    int16_t  rssi_db10;   /* -955 = -95.5 ‰¡Ï */
    uint16_t swr;         /* 100 = 1.00 */
    uint8_t  mode;
    uint8_t  ptt;
    uint8_t  wf_floor_db;
} gui_telemetry_t;

typedef struct __attribute__((packed)) {
    uint32_t vfoA;
    uint32_t vfoB;
    uint8_t  AFGain;
    uint8_t  RFGain;
    uint8_t  AGCType;
    uint8_t  mode;
    uint8_t  RFPower;
    uint8_t  RXAATT;
    uint8_t  lim_en;
    uint8_t  lim_in;
    uint8_t  lim_out;
    uint8_t  tx_monitor;
} radio_ctrl_t;

int  front_link_init(void);
bool front_link_get_gui(radio_ctrl_t *out);
bool front_link_send_tel(const gui_telemetry_t *tel);
void front_link_task(void *pvParameters);

#endif /* SRC_FRONT_H_ */
