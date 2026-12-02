#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/atomic.h>

#include "../uart2_rx.h"
#include "peer.h"

static const struct device *const link_uart = DEVICE_DT_GET(DT_NODELABEL(uart2));
static const struct device *const console = DEVICE_DT_GET(DT_NODELABEL(uart0));
static struct peer_line pending;
static size_t used;
static bool overflow;
static atomic_t rx_error;
K_MSGQ_DEFINE(peer_lines, sizeof(struct peer_line), 8, 1);

static void write_text(const struct device *uart, const char *text)
{
	while (*text != '\0') {
		uart_poll_out(uart, (uint8_t)*text++);
	}
}

void peer_write(const char *text)
{
	write_text(link_uart, text);
}

void peer_log(const char *text)
{
	write_text(console, text);
	write_text(console, "\r\n");
}

int peer_read(struct peer_line *line, k_timeout_t timeout)
{
	int result = k_msgq_get(&peer_lines, line, timeout);

	return atomic_clear(&rx_error) != 0 ? -EIO : result;
}

static void receive_isr(const struct device *dev, void *data)
{
	uint8_t byte;

	ARG_UNUSED(data);
	if (!uart_irq_update(dev) || !uart_irq_rx_ready(dev)) {
		return;
	}
	if (uart2_rx_errors() != 0) {
		atomic_set(&rx_error, 1);
	}
	while (uart_fifo_read(dev, &byte, 1) == 1) {
		if (byte == '\n') {
			pending.text[used] = '\0';
			if (overflow || k_msgq_put(&peer_lines, &pending, K_NO_WAIT) != 0) {
				atomic_set(&rx_error, 1);
			}
			used = 0;
			overflow = false;
		} else if (byte != '\r') {
			if (used < sizeof(pending.text) - 1) {
				pending.text[used++] = byte;
			} else {
				overflow = true;
			}
		}
	}
}

int main(void)
{
	if (!device_is_ready(console)) {
		return -ENODEV;
	}
	if (!device_is_ready(link_uart) ||
	    uart_irq_callback_user_data_set(link_uart, receive_isr, NULL) != 0) {
		peer_log("[B] ERRO ao iniciar UART2");
		return -ENODEV;
	}
	uart_irq_rx_enable(link_uart);
	int result = peer_run();
	if (result != 0) {
		peer_log("[B] FAIL na comunicacao UART2");
	}
	return result;
}
