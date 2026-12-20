/*
 * status.c
 *
 *  Created on: 23 нояб. 2025 г.
 *      Author: user
 */

#include "xil_printf.h"

#include <math.h>

#include "status.h"
#include "KenwoodCmd.h"
#include "hw.h"
#include "fpga.h"
#include "front.h"

static int64_t sAccum = 0;
static uint32_t value;
static s_swr swr;
static int nSend;

static gui_telemetry_t tel = {0};
static s_kenwwood_vars v;
static radio_ctrl_t r_ctrl;

void status_update(void)
{
    if(hw_IsTXOn() == 0)
    {
        value = fpga_RXA_GetRSSI();
        int32_t s = (int32_t)(sAccum >> 3);
        sAccum -= s;
        sAccum += value;

    	float rssi = log10f(s);
    	rssi = rssi * 20 - 193;
        kenwood_SetSMeter(rssi);

        // Заполняем данные для RX
        tel.rssi_db10 = (int16_t)(rssi * 10); // При необходимости пересчитайте в 0.1 дБм
        tel.swr = 100;              // На приеме КСВ = 1.00
    }
    else
    {
        hw_GetSWR(&swr);
        if(swr.swr < 1.1f) nSend = 0;
        else if(swr.swr < 1.2f) nSend = 1;
        else if(swr.swr < 1.3f) nSend = 2;
        else if(swr.swr < 1.4f) nSend = 3;
        else if(swr.swr < 1.5f) nSend = 4;
        else if(swr.swr < 1.6f) nSend = 5;
        else if(swr.swr < 1.7f) nSend = 6;
        else if(swr.swr < 1.8f) nSend = 7;
        else if(swr.swr < 1.9f) nSend = 8;
        else if(swr.swr < 2.0f) nSend = 9;
        else nSend = 10;
        kenwood_SetMeter(1, nSend);

        // Заполняем данные для TX (1.00 -> 100)
        tel.swr = (uint16_t)(swr.swr * 100.0f);
    }

    kenwood_GetTelemetryVars(&tel.vfo_hz, &tel.mode, &tel.ptt);
    tel.wf_floor_db = -100;
    front_link_send_tel(&tel);

    if(front_link_get_gui(&r_ctrl))
    {
        v.m_fa = r_ctrl.vfoA;
        v.m_fb = r_ctrl.vfoB;
        v.m_ag = r_ctrl.AFGain;
        v.m_rg = r_ctrl.RFGain;
        v.m_gt = r_ctrl.AGCType;
        v.m_md = r_ctrl.mode;
        v.m_pc = r_ctrl.RFPower;
        v.m_ra = r_ctrl.RXAATT;
//        uint8_t  lim_en;
//        uint8_t  lim_in;
//        uint8_t  lim_out;
        v.m_ml = r_ctrl.tx_monitor;
        kenwood_SetVars(&v);
    }
}

