/*
 * ad9783.h
 *
 *  Created on: 7 но€б. 2025 г.
 *      Author: user
 */

#ifndef SRC_AD9783_H_
#define SRC_AD9783_H_

#define AD9783_SPI_SELECT	0x00

#define AD9783_BIST_EN          (1 << 7)  /* 0x80: ¬ключить накопление BIST */
#define AD9783_BIST_RD          (1 << 6)  /* 0x40: «ащелкнуть результат дл€ чтени€ по SPI */
#define AD9783_BIST_CLR         (1 << 5)  /* 0x20: —бросить логику и регистры BIST */

void ad9783_InitTXADac(void);
int ad9783_run_bist(void (*trigger_fpga_test)(void), uint16_t expected_sig);
void ad9783_scan_bist(void (*trigger_fpga_test)(void));

#endif /* SRC_AD9783_H_ */
