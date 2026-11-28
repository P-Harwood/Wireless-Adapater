/** @brief Measures how deep the main stack has been since boot
 *
 *  The free part of the stack is filled with a pattern at boot. The words that still hold the pattern later on
 *  have never been used, so counting them shows the deepest the stack has been.
 *
 *  The link interrupts format their log lines with vsnprintf on top of whatever the main loop was doing,
 *  so the figure matters. BSP_CFG_STACK_MAIN_BYTES is "Main stack size" on the BSP tab of the FSP configurator.
 */
#ifndef STACK_CHECK_H
#define STACK_CHECK_H

#include <stdint.h>
#include "hal_data.h"

#define STACK_FILL_WORD 0xA5A5A5A5u /* The pattern the free part of the stack is filled with */

/** @brief Get the top of the main stack, it is the first entry of the vector table */
static inline uint32_t *stack_top(void) {
    return (uint32_t *)(uintptr_t)(*(volatile uint32_t *)(uintptr_t)SCB->VTOR);
}

/** @brief Fill the free part of the main stack with the pattern. Call it first thing in hal_entry, before any interrupt is enabled */
static inline void stack_check_init(void) {
    uint32_t *word = stack_top() - BSP_CFG_STACK_MAIN_BYTES / 4;   /* Start at the bottom of the stack */
    uint32_t *in_use = (uint32_t *)(uintptr_t)(__get_MSP() - 256); /* Stop 256 bytes below the stack pointer, the stack above that is in use */
    for (; word < in_use; word++) {
        *word = STACK_FILL_WORD;
    }
}

/** @brief Get the deepest the main stack has been since stack_check_init()
 *
 * @return How many bytes of the stack have been used. BSP_CFG_STACK_MAIN_BYTES means the stack has overflowed
 */
static inline uint32_t stack_bytes_used(void) {
    uint32_t *top = stack_top();
    uint32_t *word = top - BSP_CFG_STACK_MAIN_BYTES / 4; /* Start at the bottom of the stack */
    while (word < top && *word == STACK_FILL_WORD) {
        word++; /* Skip the words that still hold the pattern */
    }
    return (uint32_t)(top - word) * 4u; /* Everything from the first changed word up to the top has been used */
}

#endif
