#include <errno.h>
#include <limits.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include "../uart2_rx.h"
#include "uart_adapter.h"

BUILD_ASSERT(IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN));

DEVICE_DECLARE(aula10_uart_async);
static const struct device *const link_uart = DEVICE_DT_GET(DT_NODELABEL(uart2));

struct rx_buffer {
	uint8_t *bytes;
	size_t capacity;
};

/* A UART2 e de uso exclusivo do adaptador. O KL25Z tem um unico nucleo. */
static struct {
	uart_callback_t callback;
	void *user_data;
	const uint8_t *tx_bytes;
	size_t tx_length;
	size_t tx_loaded;
	struct rx_buffer current_rx;
	struct rx_buffer next_rx;
	size_t rx_used;
	size_t rx_reported;
	int32_t rx_timeout_us;
} state;

static void emit(struct uart_event event)
{
	state.callback(DEVICE_GET(aula10_uart_async), &event, state.user_data);
}

static void report_rx(void)
{
	if (state.rx_used == state.rx_reported) {
		return;
	}
	struct uart_event event = {
		.type = UART_RX_RDY,
		.data.rx = {
			.buf = state.current_rx.bytes,
			.offset = state.rx_reported,
			.len = state.rx_used - state.rx_reported,
		},
	};

	state.rx_reported = state.rx_used;
	emit(event);
}

static void release_rx(uint8_t *bytes)
{
	if (bytes != NULL) {
		emit((struct uart_event){
			.type = UART_RX_BUF_RELEASED,
			.data.rx_buf.buf = bytes,
		});
	}
}

static void rx_idle(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	unsigned int key = irq_lock();

	report_rx();
	irq_unlock(key);
}

static void tx_drained(struct k_timer *timer)
{
	unsigned int key = irq_lock();

	if (!uart_irq_tx_complete(link_uart)) {
		k_timer_start(timer, K_MSEC(1), K_NO_WAIT);
	} else {
		struct uart_event event = {
			.type = UART_TX_DONE,
			.data.tx = {.buf = state.tx_bytes, .len = state.tx_length},
		};

		state.tx_bytes = NULL;
		emit(event);
	}
	irq_unlock(key);
}

K_TIMER_DEFINE(rx_idle_timer, rx_idle, NULL);
K_TIMER_DEFINE(tx_drain_timer, tx_drained, NULL);

static void stop_rx(void)
{
	uint8_t *current = state.current_rx.bytes;
	uint8_t *next = state.next_rx.bytes;

	k_timer_stop(&rx_idle_timer);
	report_rx();
	state.current_rx = (struct rx_buffer){0};
	state.next_rx = (struct rx_buffer){0};
	state.rx_used = 0;
	state.rx_reported = 0;
	release_rx(current);
	release_rx(next);
	emit((struct uart_event){.type = UART_RX_DISABLED});
}

static void rotate_rx(void)
{
	if (state.next_rx.bytes == NULL) {
		stop_rx();
		return;
	}

	uint8_t *previous = state.current_rx.bytes;

	k_timer_stop(&rx_idle_timer);
	report_rx();
	state.current_rx = state.next_rx;
	state.next_rx = (struct rx_buffer){0};
	state.rx_used = 0;
	state.rx_reported = 0;
	release_rx(previous);
	emit((struct uart_event){.type = UART_RX_BUF_REQUEST});
}

static void receive_byte(uint8_t byte)
{
	if (state.current_rx.bytes == NULL) {
		/* Drena a UART quando o RX logico esta fechado. */
		return;
	}

	state.current_rx.bytes[state.rx_used++] = byte;
	if (state.rx_used == state.current_rx.capacity) {
		rotate_rx();
	} else if (state.rx_timeout_us != SYS_FOREVER_US) {
		k_timer_start(&rx_idle_timer, K_USEC(state.rx_timeout_us), K_NO_WAIT);
	}
}

static void link_uart_isr(const struct device *dev, void *user_data)
{
	uint8_t byte;
	unsigned int key = irq_lock();

	ARG_UNUSED(user_data);
	if (!uart_irq_update(dev)) {
		irq_unlock(key);
		return;
	}

	if (uart_irq_rx_ready(dev)) {
		int reason = uart2_rx_errors();

		if (reason > 0 && state.current_rx.bytes != NULL) {
			emit((struct uart_event){
				.type = UART_RX_STOPPED,
				.data.rx_stop = {
					.reason = reason,
					.data = {
						.buf = state.current_rx.bytes,
						.offset = state.rx_reported,
						.len = state.rx_used - state.rx_reported,
					},
				},
			});
			stop_rx();
		}
		while (uart_fifo_read(dev, &byte, 1) == 1) {
			receive_byte(byte);
		}
	}

	if (uart_irq_tx_ready(dev)) {
		state.tx_loaded += uart_fifo_fill(dev, state.tx_bytes + state.tx_loaded,
						 state.tx_length - state.tx_loaded);
		if (state.tx_loaded == state.tx_length) {
			uart_irq_tx_disable(dev);
			/* TDRE so indica FIFO livre. Aguarda TC antes de emitir TX_DONE. */
			k_timer_start(&tx_drain_timer, K_MSEC(1), K_NO_WAIT);
		}
	}
	irq_unlock(key);
}

static int callback_set(const struct device *dev, uart_callback_t callback, void *user_data)
{
	ARG_UNUSED(dev);
	unsigned int key = irq_lock();

	if (state.tx_bytes != NULL || state.current_rx.bytes != NULL) {
		irq_unlock(key);
		return -EBUSY;
	}
	state.callback = callback;
	state.user_data = user_data;
	irq_unlock(key);
	return 0;
}

static int start_tx(const struct device *dev, const uint8_t *bytes, size_t length,
		    int32_t timeout)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(timeout); /* Sem controle de fluxo. */
	if (bytes == NULL || length == 0 || length > INT_MAX) {
		return -EINVAL;
	}

	unsigned int key = irq_lock();

	if (state.tx_bytes != NULL || state.callback == NULL) {
		int error = state.tx_bytes != NULL ? -EBUSY : -EINVAL;

		irq_unlock(key);
		return error;
	}
	state.tx_bytes = bytes;
	state.tx_length = length;
	state.tx_loaded = 0;
	uart_irq_tx_enable(link_uart);
	irq_unlock(key);
	return 0;
}

static int abort_tx(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOTSUP;
}

static int enable_rx(const struct device *dev, uint8_t *bytes, size_t capacity,
		     int32_t timeout)
{
	ARG_UNUSED(dev);
	if (bytes == NULL || capacity == 0 || (timeout < 0 && timeout != SYS_FOREVER_US)) {
		return -EINVAL;
	}

	unsigned int key = irq_lock();

	if (state.current_rx.bytes != NULL || state.callback == NULL) {
		int error = state.current_rx.bytes != NULL ? -EBUSY : -EINVAL;

		irq_unlock(key);
		return error;
	}
	state.current_rx = (struct rx_buffer){.bytes = bytes, .capacity = capacity};
	state.rx_timeout_us = timeout;
	emit((struct uart_event){.type = UART_RX_BUF_REQUEST});
	irq_unlock(key);
	return 0;
}

static int supply_rx_buffer(const struct device *dev, uint8_t *bytes, size_t capacity)
{
	ARG_UNUSED(dev);
	if (bytes == NULL || capacity == 0) {
		return -EINVAL;
	}

	unsigned int key = irq_lock();
	int result = 0;

	if (state.current_rx.bytes == NULL) {
		result = -EACCES;
	} else if (state.next_rx.bytes != NULL) {
		result = -EBUSY;
	} else if (state.current_rx.bytes == bytes) {
		result = -EINVAL;
	} else {
		state.next_rx = (struct rx_buffer){.bytes = bytes, .capacity = capacity};
	}
	irq_unlock(key);
	return result;
}

static int disable_rx(const struct device *dev)
{
	ARG_UNUSED(dev);
	unsigned int key = irq_lock();

	if (state.current_rx.bytes == NULL) {
		irq_unlock(key);
		return -EFAULT;
	}
	stop_rx();
	irq_unlock(key);
	return 0;
}

static int adapter_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	if (!device_is_ready(link_uart)) {
		return -ENODEV;
	}

	int result = uart_irq_callback_user_data_set(link_uart, link_uart_isr, NULL);

	if (result == 0) {
		uart_irq_rx_enable(link_uart);
	}
	return result;
}

static DEVICE_API(uart, adapter_api) = {
	.callback_set = callback_set,
	.tx = start_tx,
	.tx_abort = abort_tx,
	.rx_enable = enable_rx,
	.rx_buf_rsp = supply_rx_buffer,
	.rx_disable = disable_rx,
};

DEVICE_DEFINE(aula10_uart_async, "AULA10_UART_ASYNC", adapter_init, NULL, NULL, NULL,
	      POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &adapter_api);

const struct device *aula10_uart_async_device(void)
{
	return DEVICE_GET(aula10_uart_async);
}
