#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "line.h"

static unsigned int feed(struct line_parser *parser, const char *input,
			 struct echo_line *finished)
{
	unsigned int lines = 0;

	for (; *input != '\0'; ++input) {
		lines += line_feed(parser, (uint8_t)*input, finished);
	}
	return lines;
}

static void expect_line(const struct echo_line *line, const char *expected, bool truncated)
{
	assert(line->length == strlen(expected));
	assert(memcmp(line->bytes, expected, line->length) == 0);
	assert(line->truncated == truncated);
}

int main(void)
{
	const char *full_line = "ABCDEFGHIJKLMNOPQRSTUVWXYZ01234";
	struct line_parser parser = {0};
	struct echo_line line;

	assert(feed(&parser, "Hello World!", &line) == 0);
	assert(feed(&parser, "\n", &line) == 1);
	expect_line(&line, "Hello World!", false);
	puts("CT1 PASS - conteudo e delimitador LF");

	assert(feed(&parser, "\r", &line) == 1);
	expect_line(&line, "", false);
	assert(feed(&parser, "\n", &line) == 0);
	assert(feed(&parser, "\n", &line) == 1);
	expect_line(&line, "", false);
	puts("CT2 PASS - linha vazia e CRLF sem eco duplo");

	assert(feed(&parser, full_line, &line) == 0);
	assert(feed(&parser, "\r\n", &line) == 1);
	expect_line(&line, full_line, false);
	assert(feed(&parser, full_line, &line) == 0);
	assert(feed(&parser, "56789ABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n", &line) == 1);
	expect_line(&line, full_line, true);
	assert(feed(&parser, "ok\r", &line) == 1);
	expect_line(&line, "ok", false);
	puts("CT3 PASS - limite de 31 bytes, truncamento e linha seguinte intacta");
	return 0;
}
