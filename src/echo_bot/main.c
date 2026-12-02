#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include "line.h"

static const struct device *const uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
static struct line_parser parser;
static atomic_t dropped_lines;
K_MSGQ_DEFINE(incoming_lines, sizeof(struct echo_line), 10, sizeof(size_t));

static void send_text(const char *text)
{
	for (; *text != '\0'; ++text) {
		uart_poll_out(uart, (uint8_t)*text);
	}
}

static void receive_isr(const struct device *dev, void *user_data)
{
	struct echo_line line;
	uint8_t byte;

	ARG_UNUSED(user_data);
	if (!uart_irq_update(dev) || !uart_irq_rx_ready(dev)) {
		return;
	}

	while (uart_fifo_read(dev, &byte, 1) == 1) {
		if (line_feed(&parser, byte, &line) &&
		    k_msgq_put(&incoming_lines, &line, K_NO_WAIT) != 0) {
			atomic_inc(&dropped_lines);
		}
	}
}

int main(void)
{
	struct echo_line line;

	if (!device_is_ready(uart) ||
	    uart_irq_callback_user_data_set(uart, receive_isr, NULL) != 0) {
		return -1;
	}

	uart_irq_rx_enable(uart);
	send_text("Hello! I'm your echo bot. Tell me something and press enter:\r\n");

	while (true) {
		k_msgq_get(&incoming_lines, &line, K_FOREVER);
		send_text("Echo: ");
		for (size_t i = 0; i < line.length; ++i) {
			uart_poll_out(uart, line.bytes[i]);
		}
		if (line.truncated) {
			send_text(" [truncada]");
		}
		send_text("\r\n");
		if (atomic_clear(&dropped_lines) != 0) {
			send_text("[ERRO] Fila de linhas cheia\r\n");
		}
	}
}
