#include <string.h>

#include "peer.h"

int peer_run(void)
{
	struct peer_line line;
	bool send_hello = false;
	bool send_closed_probe = false;

	peer_log("[B] async_peer pronto");
	for (;;) {
		int result = peer_read(&line, K_FOREVER);

		if (result != 0) {
			return result;
		}
		if (strcmp(line.text, "Loop 0:") == 0) {
			send_hello = true;
			send_closed_probe = false;
		} else if (strcmp(line.text, "Loop 1:") == 0) {
			send_hello = false;
			send_closed_probe = true;
		} else if (send_hello && strcmp(line.text, "RX is now enabled") == 0) {
			peer_write("Hello");
			peer_log("[B] TX UART2: Hello");
			send_hello = false;
		} else if (send_closed_probe && strcmp(line.text, "RX is now disabled") == 0) {
			peer_write("IGNORADO");
			peer_log("[B] TX UART2: IGNORADO");
			send_closed_probe = false;
		}
		peer_log(line.text);
	}
}
