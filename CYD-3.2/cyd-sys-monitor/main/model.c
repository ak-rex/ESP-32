#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "model.h"

#define MAX_FIELDS (MAX_CPUS + 1)

void model_reset(model_t *m)
{
	m->samples = 0;
	m->head = 0;
}

float model_at(const model_t *m, int series, int age)
{
	return m->hist[series][(m->head + HISTORY - 1 - age) % HISTORY];
}

static float percent(uint64_t part, uint64_t whole)
{
	return whole ? 100.0f * part / whole : 0;
}

static void commit(model_t *m)
{
	int h = m->head;

	for (int i = 0; i < MAX_CPUS; i++)
		m->hist[SERIES_CPU + i][h] = i < m->cpus ? m->cpu[i] : 0;
	m->hist[SERIES_MEM][h] = percent(m->mem_used, m->mem_total);
	m->hist[SERIES_SWAP][h] = percent(m->swap_used, m->swap_total);
	m->hist[SERIES_RX][h] = m->net.in;
	m->hist[SERIES_TX][h] = m->net.out;
	m->hist[SERIES_READ][h] = m->disk.in;
	m->hist[SERIES_WRITE][h] = m->disk.out;
	m->head = (h + 1) % HISTORY;
	if (m->samples < HISTORY)
		m->samples++;
}

static uint8_t checksum(const char *s, size_t n)
{
	uint8_t sum = 0;

	while (n--)
		sum ^= (uint8_t)*s++;
	return sum;
}

char *model_unwrap(char *line)
{
	char *star = strrchr(line, '*');
	char want[4];

	if (line[0] != '$' || !star)
		return NULL;
	snprintf(want, sizeof(want), "%02X", checksum(line + 1, star - line - 1));
	if (strcmp(star + 1, want))
		return NULL;
	*star = 0;
	return line + 1;
}

static int split(char *s, char **field)
{
	int n = 0;

	while (s && n < MAX_FIELDS) {
		field[n++] = s;
		s = strchr(s, ',');
		if (s)
			*s++ = 0;
	}
	return n;
}

static uint64_t number(const char *s)
{
	return strtoull(s, NULL, 10);
}

static void read_flow(flow_t *f, char **field)
{
	f->in = number(field[1]);
	f->out = number(field[2]);
	f->in_total = number(field[3]);
	f->out_total = number(field[4]);
}

static line_t read_proc(model_t *m, char **field, int n)
{
	int i = atoi(field[1]);
	int count = atoi(field[2]);

	if (count <= 0)
		m->nprocs = 0;
	if (count <= 0 || n != 7 || i < 0 || i >= MAX_PROCS)
		return count <= 0 ? LINE_LIST : LINE_NOTHING;
	proc_t *p = &m->procs[i];
	p->pid = atoi(field[3]);
	p->cpu = atoi(field[4]) / 10.0f;
	p->mem = number(field[5]) * 1024;
	snprintf(p->name, sizeof(p->name), "%s", field[6]);
	if (i < count - 1)
		return LINE_NOTHING;
	m->nprocs = i + 1;
	return LINE_LIST;
}

static line_t read_disk(model_t *m, char **field, int n)
{
	int i = atoi(field[1]);
	int count = atoi(field[2]);

	if (count <= 0)
		m->ndisks = 0;
	if (count <= 0 || n != 9 || i < 0 || i >= MAX_DISKS)
		return count <= 0 ? LINE_LIST : LINE_NOTHING;
	disk_t *d = &m->disks[i];
	d->used = number(field[3]) * 1024;
	d->avail = number(field[4]) * 1024;
	d->total = number(field[5]) * 1024;
	snprintf(d->type, sizeof(d->type), "%s", field[6]);
	snprintf(d->dev, sizeof(d->dev), "%s", field[7]);
	snprintf(d->mount, sizeof(d->mount), "%s", field[8]);
	if (i < count - 1)
		return LINE_NOTHING;
	m->ndisks = i + 1;
	return LINE_LIST;
}

line_t model_line(model_t *m, char *body)
{
	char *field[MAX_FIELDS];
	int n = split(body, field);

	if (strlen(field[0]) != 1)
		return LINE_NOTHING;

	switch (field[0][0]) {
	case 'C':
		m->cpus = n - 1;
		for (int i = 0; i < m->cpus; i++)
			m->cpu[i] = atoi(field[i + 1]) / 10.0f;
		break;
	case 'M':
		if (n != 6)
			break;
		m->mem_used = number(field[1]) * 1024;
		m->mem_total = number(field[2]) * 1024;
		m->mem_cache = number(field[3]) * 1024;
		m->swap_used = number(field[4]) * 1024;
		m->swap_total = number(field[5]) * 1024;
		break;
	case 'N':
		if (n == 5)
			read_flow(&m->net, field);
		break;
	case 'D':
		if (n == 5)
			read_flow(&m->disk, field);
		break;
	case 'P':
		return n >= 3 ? read_proc(m, field, n) : LINE_NOTHING;
	case 'F':
		return n >= 3 ? read_disk(m, field, n) : LINE_NOTHING;
	case 'T':
		commit(m);
		return LINE_SAMPLE;
	}
	return LINE_NOTHING;
}

int model_wrap(char *out, size_t max, const char *body)
{
	return snprintf(out, max, "$%s*%02X\n", body, checksum(body, strlen(body)));
}
