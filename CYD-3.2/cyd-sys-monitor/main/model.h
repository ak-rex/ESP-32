#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_CPUS 32
#define MAX_PROCS 10
#define MAX_DISKS 5
#define HISTORY 64

enum {
	SERIES_CPU = 0,
	SERIES_MEM = MAX_CPUS,
	SERIES_SWAP,
	SERIES_RX,
	SERIES_TX,
	SERIES_READ,
	SERIES_WRITE,
	SERIES_COUNT,
};

typedef enum {
	LINE_NOTHING,
	LINE_LIST,
	LINE_SAMPLE,
} line_t;

typedef struct {
	int pid;
	float cpu;
	uint64_t mem;
	char name[28];
} proc_t;

typedef struct {
	uint64_t used;
	uint64_t avail;
	uint64_t total;
	char type[12];
	char dev[28];
	char mount[36];
} disk_t;

typedef struct {
	uint64_t in;
	uint64_t out;
	uint64_t in_total;
	uint64_t out_total;
} flow_t;

typedef struct {
	int cpus;
	float cpu[MAX_CPUS];
	uint64_t mem_used;
	uint64_t mem_total;
	uint64_t mem_cache;
	uint64_t swap_used;
	uint64_t swap_total;
	flow_t net;
	flow_t disk;
	proc_t procs[MAX_PROCS];
	int nprocs;
	disk_t disks[MAX_DISKS];
	int ndisks;
	int samples;
	int head;
	float hist[SERIES_COUNT][HISTORY];
} model_t;

void model_reset(model_t *m);
float model_at(const model_t *m, int series, int age);
char *model_unwrap(char *line);
line_t model_line(model_t *m, char *body);
int model_wrap(char *out, size_t max, const char *body);
