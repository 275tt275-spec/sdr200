/*
 * lv_assert_handler.h
 *
 *  Created on: 12 дек. 2026 г.
 *      Author: user
 */

#ifndef SRC_LV_ASSERT_HANDLER_H_
#define SRC_LV_ASSERT_HANDLER_H_

#define LV_ASSERT_HANDLER do { __asm__ volatile("bkpt #0"); for(;;) {} } while(0)

#endif /* SRC_LV_ASSERT_HANDLER_H_ */
