#include <errno.h>
#include <string.h>

#include "../echo_bot/protocol.h"
#include "peer.h"

static int handshake(void)
{
	struct peer_line line;

	for (;;) {
		peer_write(ECHO_START "\r\n");
		int result = peer_read(&line, K_SECONDS(1));

		if (result == -EAGAIN) {
			continue;
		}
		if (result == 0 && strcmp(line.text, ECHO_BANNER) == 0) {
			peer_log(line.text);
			return 0;
		}
		if (result != 0) {
			return result;
		}
	}
}

static bool expect(const char *text)
{
	struct peer_line line;

	if (peer_read(&line, K_SECONDS(1)) != 0) {
		return false;
	}
	peer_log(line.text);
	return strcmp(line.text, text) == 0;
}

static bool no_extra_line(void)
{
	struct peer_line line;

	return peer_read(&line, K_MSEC(250)) == -EAGAIN;
}

int peer_run(void)
{
	peer_log("[B] echo_peer pronto");
	int result = handshake();

	if (result != 0) {
		return result;
	}
	peer_write("Hello World!\r");
	if (!expect("Echo: Hello World!") || !no_extra_line()) {
		return -EIO;
	}
	peer_log("[B] CT1 PASS");

	peer_write("\r\n");
	if (!expect("Echo: ") || !no_extra_line()) {
		return -EIO;
	}
	peer_log("[B] CT2 PASS");

	peer_write("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ\n");
	if (!expect("Echo: ABCDEFGHIJKLMNOPQRSTUVWXYZ01234 [truncada]")) {
		return -EIO;
	}
	peer_write("ok\r\n");
	if (!expect("Echo: ok") || !no_extra_line()) {
		return -EIO;
	}
	peer_log("[B] CT3 PASS");
	return 0;
}
