#ifndef UART_BRIDGE_H
#define UART_BRIDGE_H

#include <stdint.h>
#include "esp_err.h"

uint32_t uart_bridge_baud(void);
esp_err_t uart_bridge_set_baud(uint32_t baud);

/* Start the UART to TCP bridge server (if enabled in menuconfig) */
void uart_bridge_start(void);

#endif /* UART_BRIDGE_H */
