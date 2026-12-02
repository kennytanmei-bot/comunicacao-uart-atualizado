#ifndef AULA10_UART2_RX_H
#define AULA10_UART2_RX_H

#include <fsl_uart.h>
#include <zephyr/drivers/uart.h>

static inline int uart2_rx_errors(void)
{
	/* uart_err_check() do MCUX também lê D. Deixe o byte para uart_fifo_read(). */
	uint32_t status = UART_GetStatusFlags(UART2);
	int errors = 0;

	if (status & kUART_RxOverrunFlag) {
		errors |= UART_ERROR_OVERRUN;
	}
	if (status & kUART_ParityErrorFlag) {
		errors |= UART_ERROR_PARITY;
	}
	if (status & kUART_FramingErrorFlag) {
		errors |= UART_ERROR_FRAMING;
	}
	if (status & kUART_NoiseErrorFlag) {
		errors |= UART_ERROR_NOISE;
	}
	return errors;
}

#endif
