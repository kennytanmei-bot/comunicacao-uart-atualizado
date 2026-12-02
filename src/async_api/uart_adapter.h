#ifndef AULA10_UART_ADAPTER_H
#define AULA10_UART_ADAPTER_H

#include <zephyr/device.h>

const struct device *aula10_uart_async_device(void);

#endif
