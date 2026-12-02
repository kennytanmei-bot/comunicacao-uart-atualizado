/*
 * Contrato do adaptador no PC. Simula a FIFO, a interrupcao e os temporizadores
 * para exercitar o codigo real do adaptador sem o hardware.
 */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct device;
struct uart_event {
	enum {
		UART_TX_DONE, UART_RX_RDY, UART_RX_BUF_REQUEST,
		UART_RX_BUF_RELEASED, UART_RX_DISABLED, UART_RX_STOPPED,
	} type;
	union {
		struct { const uint8_t *buf; size_t len; } tx;
		struct uart_rx_event { uint8_t *buf; size_t offset; size_t len; } rx;
		struct { uint8_t *buf; } rx_buf;
		struct { int reason; struct uart_rx_event data; } rx_stop;
	} data;
};
typedef void (*uart_callback_t)(const struct device *, struct uart_event *, void *);

struct uart_driver_api {
	int (*callback_set)(const struct device *, uart_callback_t, void *);
	int (*tx)(const struct device *, const uint8_t *, size_t, int32_t);
	int (*tx_abort)(const struct device *);
	int (*rx_enable)(const struct device *, uint8_t *, size_t, int32_t);
	int (*rx_buf_rsp)(const struct device *, uint8_t *, size_t);
	int (*rx_disable)(const struct device *);
};
struct device {
	const struct uart_driver_api *api;
	int (*init)(const struct device *);
};

static const struct device mock_uart;
#define UART2 (&mock_uart)
enum {
	kUART_ParityErrorFlag = 1, kUART_FramingErrorFlag = 2,
	kUART_NoiseErrorFlag = 4, kUART_RxOverrunFlag = 8,
};
enum {
	UART_ERROR_OVERRUN = 1, UART_ERROR_PARITY = 2,
	UART_ERROR_FRAMING = 4, UART_ERROR_NOISE = 32,
};
static uint32_t rx_flags;
static void (*mock_isr)(const struct device *, void *);
static bool tx_irq, rx_irq, tx_complete;
static const uint8_t *rx_fifo;
static size_t rx_fifo_count;
static uint8_t sent[32];
static size_t sent_count;

#define ARG_UNUSED(x) ((void)(x))
#define BUILD_ASSERT(x) _Static_assert((x), #x)
#define IS_ENABLED(x) 1
#define DEVICE_DT_GET(node) (&mock_uart)
#define DEVICE_DECLARE(id) extern const struct device id
#define DEVICE_GET(id) (&id)
#define DEVICE_API(kind, name) const struct uart_driver_api name
#define DEVICE_DEFINE(id, name, init_fn, pm, data, cfg, level, priority, driver_api) \
	const struct device id = {.api = driver_api, .init = init_fn}

#define SYS_FOREVER_US (-1)
#define K_NO_WAIT 0
#define K_USEC(us) (us)
#define K_MSEC(ms) ((ms) * 1000)
struct k_timer {
	void (*expire)(struct k_timer *);
	int delay_us;
	bool armed;
};
#define K_TIMER_DEFINE(name, on_expiry, on_stop) struct k_timer name = {.expire = on_expiry}

static void k_timer_start(struct k_timer *timer, int duration, int period)
{
	assert(period == K_NO_WAIT);
	timer->delay_us = duration;
	timer->armed = true;
}

static void k_timer_stop(struct k_timer *timer) { timer->armed = false; }
static void fire_timer(struct k_timer *timer)
{
	assert(timer->armed);
	timer->armed = false;
	timer->expire(timer);
}

static unsigned int irq_lock(void) { return 0; }
static void irq_unlock(unsigned int key) { ARG_UNUSED(key); }
static bool device_is_ready(const struct device *dev) { return dev == &mock_uart; }
static bool uart_irq_update(const struct device *dev) { return device_is_ready(dev); }
static uint32_t UART_GetStatusFlags(const struct device *dev)
{
	assert(device_is_ready(dev));
	return rx_flags;
}

static int uart_irq_callback_user_data_set(const struct device *dev,
					   void (*callback)(const struct device *, void *),
					   void *user_data)
{
	assert(device_is_ready(dev) && user_data == NULL);
	mock_isr = callback;
	return 0;
}

static void uart_irq_rx_enable(const struct device *dev) { assert(device_is_ready(dev)); rx_irq = true; }
static void uart_irq_tx_enable(const struct device *dev) { assert(device_is_ready(dev)); tx_irq = true; }
static void uart_irq_tx_disable(const struct device *dev) { assert(device_is_ready(dev)); tx_irq = false; }
static bool uart_irq_rx_ready(const struct device *dev) { return device_is_ready(dev) && rx_irq && rx_fifo_count; }
static bool uart_irq_tx_ready(const struct device *dev) { return device_is_ready(dev) && tx_irq; }
static bool uart_irq_tx_complete(const struct device *dev) { return device_is_ready(dev) && tx_complete; }

static int uart_fifo_read(const struct device *dev, uint8_t *dst, int size)
{
	assert(device_is_ready(dev) && size == 1);
	if (rx_fifo_count == 0) {
		return 0;
	}
	*dst = *rx_fifo++;
	--rx_fifo_count;
	return 1;
}

static int uart_fifo_fill(const struct device *dev, const uint8_t *src, int size)
{
	assert(device_is_ready(dev) && size > 0 && sent_count < sizeof(sent));
	sent[sent_count++] = *src;
	return 1;
}

#include "../src/async_api/uart_adapter.c"

static uint8_t rx_test_buffers[2][4];
static size_t next_buffer = 1;
static uint8_t received[32];
static size_t received_count;
static size_t reported_offsets[8];
static size_t report_count;
static size_t releases, disables, transmissions, rx_stops;

static void collect(const struct device *dev, struct uart_event *event, void *data)
{
	assert(dev == aula10_uart_async_device() && data == NULL);
	switch (event->type) {
	case UART_TX_DONE:
		assert(event->data.tx.len == 3);
		++transmissions;
		break;
	case UART_RX_BUF_REQUEST:
		assert(dev->api->rx_buf_rsp(dev, rx_test_buffers[next_buffer],
					    sizeof(rx_test_buffers[0])) == 0);
		next_buffer ^= 1U;
		break;
	case UART_RX_RDY:
		assert(report_count < sizeof(reported_offsets) / sizeof(reported_offsets[0]));
		reported_offsets[report_count++] = event->data.rx.offset;
		assert(received_count + event->data.rx.len <= sizeof(received));
		memcpy(received + received_count, event->data.rx.buf + event->data.rx.offset,
		       event->data.rx.len);
		received_count += event->data.rx.len;
		break;
	case UART_RX_BUF_RELEASED:
		++releases;
		break;
	case UART_RX_DISABLED:
		++disables;
		break;
	case UART_RX_STOPPED:
		assert(event->data.rx_stop.reason == UART_ERROR_FRAMING);
		++rx_stops;
		break;
	}
}

static void receive(const char *input)
{
	rx_fifo = (const uint8_t *)input;
	rx_fifo_count = strlen(input);
	mock_isr(&mock_uart, NULL);
	assert(rx_fifo_count == 0);
}

int main(void)
{
	const struct device *dev = aula10_uart_async_device();
	const uint8_t payload[] = {1, 0, 255};

	assert(dev->init(dev) == 0);
	assert(dev->api->callback_set(dev, collect, NULL) == 0);
	assert(dev->api->tx(dev, payload, sizeof(payload), SYS_FOREVER_US) == 0);
	assert(dev->api->tx(dev, payload, sizeof(payload), SYS_FOREVER_US) == -EBUSY);
	assert(sent_count == 0);
	for (size_t i = 0; i < sizeof(payload); ++i) {
		mock_isr(&mock_uart, NULL);
	}
	assert(sent_count == sizeof(payload) && memcmp(sent, payload, sizeof(payload)) == 0);
	assert(transmissions == 0 && !tx_irq && tx_drain_timer.armed);
	fire_timer(&tx_drain_timer);
	assert(transmissions == 0 && tx_drain_timer.armed);
	tx_complete = true;
	fire_timer(&tx_drain_timer);
	assert(transmissions == 1 && !tx_drain_timer.armed);
	puts("PASS - TX nao bloqueante e TX_DONE apos a conclusao fisica sinalizada");

	receive("fora");
	assert(received_count == 0);
	assert(dev->api->rx_enable(dev, rx_test_buffers[0], sizeof(rx_test_buffers[0]), 3000) == 0);
	receive("AB");
	assert(received_count == 0 && rx_idle_timer.armed && rx_idle_timer.delay_us == 3000);
	fire_timer(&rx_idle_timer);
	assert(received_count == 2 && reported_offsets[0] == 0);
	receive("CDEF");
	assert(received_count == 4 && reported_offsets[1] == 2 && releases == 1);
	fire_timer(&rx_idle_timer);
	assert(received_count == 6 && reported_offsets[2] == 0);
	receive("G");
	assert(dev->api->rx_disable(dev) == 0);
	assert(received_count == 7 && memcmp(received, "ABCDEFG", 7) == 0);
	assert(reported_offsets[3] == 2 && releases == 3 && disables == 1);
	assert(!rx_idle_timer.armed);
	receive("fora");
	assert(received_count == 7 && report_count == 4);
	puts("PASS - RX por inatividade e buffer cheio, offsets, descarte e fechamento");

	next_buffer = 1;
	assert(dev->api->rx_enable(dev, rx_test_buffers[0], sizeof(rx_test_buffers[0]), 3000) == 0);
	rx_flags = kUART_FramingErrorFlag;
	receive("X");
	assert(rx_stops == 1 && received_count == 7 && disables == 2);
	puts("PASS - erro de enquadramento encerra o RX sem entregar o byte inválido");
	return 0;
}
