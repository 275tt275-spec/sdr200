/*
 * fpga.c
 *
 *  Created on: 20 окт. 2025 г.
 *      Author: VictorT
 */

#include "xparameters.h"
#include "xbram.h"
#include "xil_cache.h"
#include "xllfifo.h"
#include <stdio.h>
#include <math.h>

#include "ethernet.h"
#include "fpga.h"
#include "status.h"
#include "hw.h"

static XBram Bram;
static XLlFifo Fifo;
static uint32_t iq_buffer[UDPIO_PACKET_SIZE/sizeof(uint32_t)];
static uint32_t fpga_status;
static int nOldPtt = 0;
static inline void fpga_write(uint16_t addr, uint32_t value);
static inline uint32_t fpga_read(uint16_t addr);
static void fpga_write_fir(uint16_t reg_addr, const uint32_t* coeffs, size_t count);

void fpga_init(void)
{
	int Status;
	XBram_Config *XBramConfig = XBram_LookupConfig(BRAM_DEVICE_ID);

	if (XBramConfig == (XBram_Config *) NULL) {
		return;
	}

	Status = XBram_CfgInitialize(&Bram, XBramConfig,
			XBramConfig->CtrlBaseAddress);
	if (Status != XST_SUCCESS) {
		return;
	}

	Status = XBram_SelfTest(&Bram, XBRAM_IR_ALL_MASK);
	if (Status != XST_SUCCESS) {
		return;
	}

	XLlFifo_Config *FifoConfig = XLlFfio_LookupConfig(XPAR_AXI_FIFO_WB_DEVICE_ID);
	Status = XLlFifo_CfgInitialize(&Fifo, FifoConfig, FifoConfig->BaseAddress);
	if (Status != XST_SUCCESS) {
		return;
	}

	XLlFifo_IntClear(&Fifo, 0xffffffff);

	fpga_write(FPGA_HW_RESET, 0);
}

void fpga_tick(void)
{
	static int nReadStatus = 0;
	int n;
#if 0
	uint32_t words = XLlFifo_iRxOccupancy(&Fifo);
	if(words >= (UDPIO_PACKET_SIZE / sizeof(iq_buffer[0])))
	{
		for(n = 0; n < (UDPIO_PACKET_SIZE / sizeof(iq_buffer[0])); n++)
		{
			iq_buffer[n] = XLlFifo_RxGetWord(&Fifo);
		}

		ethernet_SendIQ((uint8_t*)iq_buffer, sizeof(iq_buffer));
	}
#else
	uint32_t word_count = UDPIO_PACKET_SIZE / sizeof(iq_buffer[0]);
	if (XLlFifo_iRxOccupancy(&Fifo) >= word_count) {
	    XLlFifo_Read(&Fifo, iq_buffer, UDPIO_PACKET_SIZE);
	    ethernet_SendIQ((uint8_t*)iq_buffer, sizeof(iq_buffer));
	}
#endif
	if(++nReadStatus == READ_STATUS_TIMEOUT)
	{
		nReadStatus = 0;
		status_update();
	}

	fpga_status = fpga_SetStatus();
	if((fpga_status & FPGA_HW_CTRL_PTT) != nOldPtt)
	{
		nOldPtt = fpga_status & FPGA_HW_CTRL_PTT;
		hw_SetPTT(nOldPtt, TX_INPUT);
	}
}

inline void fpga_RXA_DDSNR(uint32_t value)
{
	fpga_write(FPGA_RXA_DDS_NR, value);
}

inline void fpga_RXA_DDSWB(uint32_t value)
{
	fpga_write(FPGA_RXA_DDS_WB, value);
}

inline void fpga_RXA_MOD(uint32_t value)
{
	fpga_write(FPGA_RXA_MOD, value);
}

inline void fpga_RXA_LSB(uint32_t value)
{
	fpga_write(FPGA_RXA_LSB, value);
}

inline void fpga_RXA_FOSGAIN(uint32_t value)
{
	fpga_write(FPGA_RXA_FOS_GAIN, value);
}

inline void fpga_RXA_OFFSET(uint32_t value)
{
	fpga_write(FPGA_RXA_OFFSET, value);
}

inline void fpga_RXA_GainRF(uint32_t value)
{
	fpga_write(FPGA_RXA_RF_GAIN, value);
}

void fpga_RXA_AGC(s_agc* agc)
{
	fpga_write(FPGA_RXA_AGC_ON, agc->hold_on);
	fpga_write(FPGA_RXA_AGC_MAX, agc->rssi_max);
	fpga_write(FPGA_RXA_AGC_MAX2, agc->rssi_max_fast);
	fpga_write(FPGA_RXA_AGC_MIN, agc->rssi_min);
	fpga_write(FPGA_RXA_AGC_MIN2, agc->rssi_min_fast);
	fpga_write(FPGA_RXA_AGC_INC, (agc->gain_inc_fast << 16) | agc->gain_inc);
	fpga_write(FPGA_RXA_AGC_DEC, (agc->gain_dec_fast << 16) | agc->gain_dec);
}

void fpga_RXA_FOS(const uint32_t* p)
{
	fpga_write_fir(FPGA_RXA_FOS_COEFF, p, 64);
}

void fpga_RXA_LP(const uint32_t* p)
{
	fpga_write_fir(FPGA_RXA_AUDIO_LP, p, 32);
}

void fpga_RXA_HP(const uint32_t* p)
{
	fpga_write_fir(FPGA_RXA_AUDIO_HP, p, 64);
}

inline void fpga_RXA_AudioCorrect(uint8_t value)
{
	fpga_write(FPGA_RXA_AUDIO_CORR, value);
}

inline uint32_t fpga_RXA_GetRSSI(void)
{
	return fpga_read(FPGA_RXA_GET);
}

void fpga_TXA_Enable(int enable)
{
#if 1
	if(enable == 1)
	{
		fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ON | FPGA_TXA_CTRL_ADC1);
		fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ON | FPGA_TXA_CTRL_HW | FPGA_TXA_CTRL_ADC1);
	}
	else
	{
		fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ADC1);
	}
#else
	if(enable == 1)
	{
		if(iqCan == 1)
		{
			fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ON | FPGA_TXA_CTRL_IQ);
			fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ON | FPGA_TXA_CTRL_HW | FPGA_TXA_CTRL_IQ);
		}
		else
		{
			fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ON);
			fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_ON | FPGA_TXA_CTRL_HW);
		}
	}
	else
	{
		if(iqCan == 1)
			fpga_write(FPGA_TXA_CTRL, FPGA_TXA_CTRL_IQ);
		else
			fpga_write(FPGA_TXA_CTRL, 0);
	}
#endif
}

inline void fpga_TXA_DDS(uint32_t value)
{
	fpga_write(FPGA_TXA_DDS, value);
}

inline void fpga_TXA_OFFSET(uint32_t value)
{
	fpga_write(FPGA_TXA_J3E, value);
}

inline void fpga_TXA_CTRL(uint32_t value)
{
	fpga_write(FPGA_TXA_CTRL, value);
}

inline void fpga_TXA_MOD(uint32_t value)
{
	fpga_write(FPGA_TXA_MOD, value);
}

inline void fpga_TXA_LSB(uint32_t value)
{
	fpga_write(FPGA_TXA_LSB, value);
}

void fpga_TXA_FOS(const uint32_t* p)
{
	fpga_write(FPGA_TXA_FOS_COEFF, *p++ | (1 << 31));

	for(int n = 0; n < 63; n++)
		fpga_write(FPGA_TXA_FOS_COEFF, *p++);
}

inline void fpga_TXA_FOSGAIN(uint32_t value)
{
	fpga_write(FPGA_TXA_FOS_GAIN, value);
}

inline void fpga_TXA_AUDIOGAIN(uint32_t value)
{
	fpga_write(FPGA_TXA_AUDIO_GAIN, value);
}

inline void fpga_TXA_AudioShift(uint32_t value)
{
	fpga_write(FPGA_TXA_AUDIO_SHIFT, value);
}

inline void fpga_TXA_ResamplerGain(uint32_t value)
{
	fpga_write(FPGA_TXA_GAIN, value);
}

void fpga_GetSWR(s_swr* swr)
{
	uint32_t value;
	value = fpga_read(FPGA_REG_MAG);
	swr->magA = (uint16_t)(value >> 16);
	swr->magB = (uint16_t)value;
	value = fpga_read(FPGA_REG_ANGLE);
	swr->angA = (uint16_t)(value >> 16);
	swr->angB = (uint16_t)value;
}

void fpga_LIM_Enable(int enable)
{
	if(enable == 1)
	{
		fpga_write(FPGA_LIM_CTRL, 1);
	}
	else
	{
		fpga_write(FPGA_LIM_CTRL, 0);
	}
}

void fpga_LIM_Set(s_limiter* lim)
{
	fpga_write(FPGA_LIM_IN, lim->in_gain);
	fpga_write(FPGA_LIM_LIMIT, lim->limit);
	fpga_write(FPGA_LIM_OUT, lim->out_gain);
	fpga_write(FPGA_LIM_PHASE, lim->dds_phase);
	fpga_write(FPGA_LIM_OVER, lim->overshoot);
}

void fpga_LIM_FIR(const uint32_t* p)
{

}

void fpga_LinearReset(void)
{
    fpga_write(FPGA_LIN_CTRL, FPGA_LINER_CLR);
    fpga_write(FPGA_LIN_CTRL, 0);
}

void fpga_LinearEnable(s_linear* lin, int enable)
{
//    fpga_write(FPGA_LIN_CTRL, FPGA_LINER_CLR);

    if(enable == 1)
    {
		vTaskDelay(pdMS_TO_TICKS( LINEAR_ON_DELAY ));
        fpga_write(FPGA_LIN_CTRL, FPGA_LINER_ON);
		vTaskDelay(pdMS_TO_TICKS( LINEAR_SET_DELAY ));
	    fpga_write(FPGA_LIN_CTRL, FPGA_LINER_ON | FPGA_LIN_PHASE_SLOW);
    }
    else
    {
        fpga_write(FPGA_LIN_CTRL, FPGA_LINER_CLR);
        fpga_write(FPGA_LIN_CTRL, 0);
    }
}

void fpga_LinearInit(s_linear* lin)
{
	fpga_LinearReset();
	fpga_write(FPGA_LIN_AGC_K, lin->agc_k);
	fpga_write(FPGA_LIN_PHASE_K, lin->phase_k);
    fpga_LinearSetCoeff(lin);
}

void fpga_LinearSetIQGain(s_linear* lin)
{
	fpga_write(FPGA_LIN_GAINI, lin->gain_i);
	fpga_write(FPGA_LIN_GAINQ, lin->gain_q);
}

void fpga_LinearSetIQCorr(s_linear* lin)
{
	fpga_write(FPGA_LIN_AMPI, lin->i_corr_gain);
	fpga_write(FPGA_LIN_AMPQ, lin->q_corr_gain);
}

void fpga_LinearSetIQDC(s_linear* lin)
{
	fpga_write(FPGA_LIN_DCI, lin->dc_i);
	fpga_write(FPGA_LIN_DCQ, lin->dc_q);
}

void fpga_LinearSetIQPhi(s_linear* lin)
{
	fpga_write(FPGA_LIN_PHI_SIN, lin->phi_sin);
	fpga_write(FPGA_LIN_PHI_COS, lin->phi_cos);
}

void fpga_LinearSetCoeff(s_linear* lin)
{
    fpga_write(FPGA_LIN_CORR_KPROP, lin->prop);
    fpga_write(FPGA_LIN_CORR_KDIFF, lin->diff);
    fpga_write(FPGA_LIN_CORR_KSTAB, lin->stab);
}

uint32_t fpga_GetMaxValues(void)
{
	uint32_t ret = fpga_read(FPGA_TXA_OVER);
	fpga_write(FPGA_TXA_RESET_OVER, 0);
	return ret;
}

inline uint32_t fpga_SetStatus(void)
{
	return fpga_read(FPGA_HW_CTRL);
}

void fpga_SetADC(s_adc* adc)
{
	fpga_write(FPGA_ADC_SET, (adc->adc1_phase << 16) | adc->adc0_gain);
//	fpga_write(FPGA_ADC_DC, (adc->adc1_dc << 16) | adc->adc0_dc);
}

static void fpga_write_fir(uint16_t reg_addr, const uint32_t* coeffs, size_t count)
{
    if (coeffs == NULL || count == 0) return;
    fpga_write(reg_addr, coeffs[0] | (1UL << 31));
    for (size_t n = 1; n < count; n++) {
        fpga_write(reg_addr, coeffs[n]);
    }
}

inline void fpga_write(uint16_t addr, uint32_t value)
{
	XBram_WriteReg(XPAR_BRAM_0_BASEADDR, addr << 2, value);
}

inline uint32_t fpga_read(uint16_t addr)
{
	return XBram_ReadReg(XPAR_BRAM_0_BASEADDR, addr << 2);
}

void fpga_TXA_BistMode(int enable)
{
    if (enable) {
        fpga_write(FPGA_TXA_TEST, FPGA_TXA_TEST_BIST_MODE);
    } else {
        fpga_write(FPGA_TXA_TEST, 0);
    }
}

void fpga_TXA_BistTrigger(void)
{
    /* Формируем передний фронт бита BIST_TRIG при включенном BIST_MODE */
    fpga_write(FPGA_TXA_TEST, FPGA_TXA_TEST_BIST_MODE | FPGA_TXA_TEST_BIST_TRIG);

    /* Небольшая пауза (считывание любого регистра гарантирует завершение AXI-транзакции) */
    (void)fpga_read(FPGA_HW_CTRL);

    /* Сбрасываем триггер, оставляя BIST_MODE активным (на выходе ЦАП снова 0x0000) */
    fpga_write(FPGA_TXA_TEST, FPGA_TXA_TEST_BIST_MODE);
}

void fpga_TXA_BistCalMode(int enable)
{
    if (enable) {
        fpga_write(FPGA_TXA_TEST, FPGA_TXA_TEST_BIST_MODE | FPGA_TXA_TEST_BIST_CAL);
    } else {
        fpga_write(FPGA_TXA_TEST, 0);
    }
}


