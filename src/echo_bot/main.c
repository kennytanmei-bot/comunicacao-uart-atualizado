#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include "line.h"
#include "protocol.h"

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(uart2));
static const struct device *const console = DEVICE_DT_GET(DT_NODELABEL(uart0));
static struct line_parser parser;
static atomic_t dropped_lines;
K_MSGQ_DEFINE(incoming_lines, sizeof(struct echo_line), 10, sizeof(size_t));

static void send_text(const struct device *dev, const char *text)
{
	for (; *text != '\0'; ++text) {
		uart_poll_out(dev, (uint8_t)*text);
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

	if (!device_is_ready(console)) {
		return -1;
	}
	if (!device_is_ready(uart) ||
	    uart_irq_callback_user_data_set(uart, receive_isr, NULL) != 0) {
		send_text(console, "[A] ERRO ao iniciar UART2\r\n");
		return -1;
	}

	uart_irq_rx_enable(uart);
	send_text(console, "[A] echo_bot pronto\r\n");

	while (true) {
		k_msgq_get(&incoming_lines, &line, K_FOREVER);
		if (line.length == sizeof(ECHO_START) - 1 &&
		    memcmp(line.bytes, ECHO_START, line.length) == 0) {
			send_text(uart, ECHO_BANNER "\r\n");
			send_text(console, "[A] Pedido de inicio recebido pela UART2\r\n");
			continue;
		}

		send_text(uart, "Echo: ");
		for (size_t i = 0; i < line.length; ++i) {
			uart_poll_out(uart, line.bytes[i]);
		}
		if (line.truncated) {
			send_text(uart, " [truncada]");
		}
		send_text(uart, "\r\n");
		if (atomic_clear(&dropped_lines) != 0) {
			send_text(uart, "[ERRO] Fila de linhas cheia\r\n");
		}
	}
}
