#include "line.h"

bool line_feed(struct line_parser *parser, uint8_t byte, struct echo_line *finished)
{
	if (parser->skip_lf) {
		parser->skip_lf = false;
		if (byte == '\n') {
			return false;
		}
	}

	if (byte == '\r' || byte == '\n') {
		*finished = parser->pending;
		parser->pending.length = 0;
		parser->pending.truncated = false;
		parser->skip_lf = byte == '\r';
		return true;
	}

	if (parser->pending.length < sizeof(parser->pending.bytes)) {
		parser->pending.bytes[parser->pending.length++] = byte;
	} else {
		parser->pending.truncated = true;
	}
	return false;
}
