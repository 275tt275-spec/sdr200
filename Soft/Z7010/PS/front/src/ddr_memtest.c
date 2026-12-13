#include <stdint.h>
#include "xil_cache.h"
#include "xil_printf.h"

static uint32_t addr_pat(uintptr_t addr, uint32_t seed)
{
    uint32_t x = (uint32_t)(addr >> 2);
    x ^= x >> 16;
    x *= 0x7FEB352DU;
    x ^= x >> 15;
    x *= 0x846CA68BU;
    x ^= x >> 16;
    return x ^ seed;
}

/* start_addr и size_bytes должны быть кратны 64 байтам */
int ddr_memtest_range(uintptr_t start_addr, uint32_t size_bytes)
{
    if ((start_addr & 63U) != 0U || (size_bytes & 63U) != 0U || size_bytes == 0U) {
        xil_printf("[DDR TEST] bad align/size: 0x%08lx (%lu)\r\n",
                   (unsigned long)start_addr, (unsigned long)size_bytes);
        return -1;
    }

    volatile uint32_t *p = (volatile uint32_t *)start_addr;
    const uint32_t words = size_bytes / 4U;

    /* 1. Линии данных на первом слове */
    for (uint32_t bit = 0; bit < 32U; bit++) {
        uint32_t pat = 1U << bit;
        p[0] = pat;
        Xil_DCacheFlushRange(start_addr, 64U);
        Xil_DCacheInvalidateRange(start_addr, 64U);
        uint32_t got = p[0];
        if (got != pat) {
            xil_printf("[DDR FAIL] data bit %lu: got=%08lx exp=%08lx\r\n",
                       (unsigned long)bit, (unsigned long)got, (unsigned long)pat);
            return -1;
        }
    }

    /* 2. Адресный паттерн + инверсия (ловит алиасинг, CPU1 и DMA) */
    const uint32_t seeds[2] = { 0x13579BDFU, ~0x13579BDFU };
    for (uint32_t s = 0; s < 2U; s++) {
        for (uint32_t i = 0; i < words; i++) {
            p[i] = addr_pat(start_addr + (uintptr_t)i * 4U, seeds[s]);
        }

        Xil_DCacheFlushRange(start_addr, size_bytes);
        Xil_DCacheInvalidateRange(start_addr, size_bytes);

        for (uint32_t i = 0; i < words; i++) {
            uint32_t exp = addr_pat(start_addr + (uintptr_t)i * 4U, seeds[s]);
            uint32_t got = p[i];
            if (got != exp) {
                xil_printf("[DDR FAIL] @ 0x%08lx: got=%08lx exp=%08lx (xor=%08lx)\r\n",
                           (unsigned long)(start_addr + (uintptr_t)i * 4U),
                           (unsigned long)got,
                           (unsigned long)exp,
                           (unsigned long)(got ^ exp));
                return -1;
            }
        }
    }

    xil_printf("[DDR OK] 0x%08lx .. 0x%08lx (%lu MB)\r\n",
               (unsigned long)start_addr,
               (unsigned long)(start_addr + size_bytes - 1U),
               (unsigned long)(size_bytes / (1024U * 1024U)));
    return 0;
}
