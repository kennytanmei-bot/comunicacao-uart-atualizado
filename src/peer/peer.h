#ifndef AULA10_PEER_H
#define AULA10_PEER_H

#include <zephyr/kernel.h>

struct peer_line {
	char text[128];
};

int peer_read(struct peer_line *line, k_timeout_t timeout);
void peer_write(const char *text);
void peer_log(const char *text);
int peer_run(void);

#endif
