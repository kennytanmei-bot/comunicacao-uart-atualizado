#include <errno.h>
#include <inttypes.h>
#include <string.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "uart_adapter.h"

#define PERIOD_MS 5000
#define RX_IDLE_US 3000
#define RX_BUFFER_SIZE 32
#define PACKET_SIZE 5

struct rx_chunk {
	size_t length;
	uint8_t bytes[RX_BUFFER_SIZE];
};

static const struct device *uart;
static uint8_t rx_buffers[2][RX_BUFFER_SIZE];
static uint8_t next_rx_buffer;
static bool tx_aborted;
static atomic_t rx_error;
K_SEM_DEFINE(tx_done, 0, 1);
K_SEM_DEFINE(rx_disabled, 0, 1);
K_MSGQ_DEFINE(rx_events, sizeof(struct rx_chunk), 8, sizeof(size_t));

static void uart_event(const struct device *dev, struct uart_event *event, void *user_data)
{
	ARG_UNUSED(user_data);

	switch (event->type) {
	case UART_TX_DONE:
	case UART_TX_ABORTED:
		tx_aborted = event->type == UART_TX_ABORTED;
		k_sem_give(&tx_done);
		break;
	case UART_RX_BUF_REQUEST: {
		int result = uart_rx_buf_rsp(dev, rx_buffers[next_rx_buffer], RX_BUFFER_SIZE);

		if (result == 0) {
			next_rx_buffer ^= 1U;
		} else {
			atomic_set(&rx_error, result);
		}
		break;
	}
	case UART_RX_RDY: {
		struct rx_chunk chunk = {.length = event->data.rx.len};

		memcpy(chunk.bytes, event->data.rx.buf + event->data.rx.offset, chunk.length);
		if (k_msgq_put(&rx_events, &chunk, K_NO_WAIT) != 0) {
			atomic_set(&rx_error, -ENOBUFS);
		}
		break;
	}
	case UART_RX_STOPPED:
		atomic_set(&rx_error, -EIO);
		break;
	case UART_RX_DISABLED:
		k_sem_give(&rx_disabled);
		break;
	case UART_RX_BUF_RELEASED:
		break;
	}
}

static int send_text(const char *text)
{
	int result = uart_tx(uart, (const uint8_t *)text, strlen(text), SYS_FOREVER_US);

	if (result != 0) {
		return result;
	}
	k_sem_take(&tx_done, K_FOREVER);
	return tx_aborted ? -EIO : 0;
}

static int send_rx_event(const struct rx_chunk *chunk)
{
	static const char hex[] = "0123456789ABCDEF";
	char report[64 + 4 * RX_BUFFER_SIZE];
	size_t pos = sizeof("UART callback: RX_RDY\r\nData (HEX):") - 1;

	memcpy(report, "UART callback: RX_RDY\r\nData (HEX):", pos);
	for (size_t i = 0; i < chunk->length; ++i) {
		uint8_t byte = chunk->bytes[i];

		report[pos++] = ' ';
		report[pos++] = hex[byte >> 4];
		report[pos++] = hex[byte & 15];
	}
	memcpy(report + pos, "\r\nData (ASCII): ", sizeof("\r\nData (ASCII): ") - 1);
	pos += sizeof("\r\nData (ASCII): ") - 1;
	for (size_t i = 0; i < chunk->length; ++i) {
		uint8_t byte = chunk->bytes[i];

		report[pos++] = byte >= 32 && byte <= 126 ? byte : '.';
	}
	memcpy(report + pos, "\r\n", sizeof("\r\n"));
	return send_text(report);
}

static int send_packet(unsigned int index)
{
	char payload[PACKET_SIZE + 1] = ": 0\r\n";

	/* O prefixo dá contexto ao registro de cinco bytes na captura serial. */
	payload[2] = '0' + index;
	int result = send_text("Packet");
	return result == 0 ? send_text(payload) : result;
}

static int send_burst(uint32_t loop)
{
	char line[64];
	unsigned int packet_count = (loop + 2U) % 4U + 1U;

	snprintk(line, sizeof(line), "Loop %" PRIu32 ":\r\n"
		 "Sending %u packets (packet size: %u)\r\n",
		 loop, packet_count, (unsigned int)PACKET_SIZE);
	int result = send_text(line);

	for (unsigned int index = 0; result == 0 && index < packet_count; ++index) {
		result = send_packet(index);
	}
	return result;
}

static int receive_until(int64_t deadline)
{
	struct rx_chunk chunk;
	int result;

	next_rx_buffer = 1;
	result = uart_rx_enable(uart, rx_buffers[0], RX_BUFFER_SIZE, RX_IDLE_US);
	if (result != 0) {
		return result;
	}

	result = send_text("RX is now enabled\r\n");
	while (result == 0 && k_uptime_get() < deadline &&
	       k_msgq_get(&rx_events, &chunk, K_TIMEOUT_ABS_MS(deadline)) == 0) {
		result = send_rx_event(&chunk);
	}

	int disable_result = uart_rx_disable(uart);

	if (disable_result != 0 && disable_result != -EFAULT) {
		return disable_result;
	}
	k_sem_take(&rx_disabled, K_FOREVER);
	while (result == 0 && k_msgq_get(&rx_events, &chunk, K_NO_WAIT) == 0) {
		result = send_rx_event(&chunk);
	}
	return result != 0 ? result : (int)atomic_clear(&rx_error);
}

static int run(void)
{
	int64_t deadline = k_uptime_get() + PERIOD_MS;
	uint32_t loop = 0;
	int result = 0;

	while (result == 0) {
		k_sleep(K_TIMEOUT_ABS_MS(deadline));
		result = send_burst(loop);
		deadline += PERIOD_MS;
		if (result == 0) {
			result = loop % 2U == 0 ? receive_until(deadline) :
						send_text("RX is now disabled\r\n");
		}
		++loop;
	}
	return result;
}

int main(void)
{
	uart = aula10_uart_async_device();
	if (!device_is_ready(uart) || uart_callback_set(uart, uart_event, NULL) != 0) {
		return -ENODEV;
	}

	int result = run();
	char error[40];

	snprintk(error, sizeof(error), "[ERRO] UART codigo=%d\r\n", result);
	(void)send_text(error);
	return result;
}
