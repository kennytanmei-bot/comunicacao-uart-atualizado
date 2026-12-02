#ifndef AULA10_LINE_H
#define AULA10_LINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LINE_MAX_BYTES 31

struct echo_line {
	uint8_t bytes[LINE_MAX_BYTES];
	size_t length;
	bool truncated;
};

struct line_parser {
	struct echo_line pending;
	bool skip_lf;
};

bool line_feed(struct line_parser *parser, uint8_t byte, struct echo_line *finished);

#endif
