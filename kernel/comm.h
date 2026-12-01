#ifndef MEMKERNEL_COMM_H
#define MEMKERNEL_COMM_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/types.h>
#endif

#define ARC_PATH_MAX 256

struct CopyMemory
{
	pid_t pid;
	uintptr_t addr;
	void *buffer;
	size_t size;
};

struct ModuleBase
{
	pid_t pid;
	char *name;
	uintptr_t base;
};

struct ProcessPid
{
	const char *name;
	pid_t pid;
};

enum Operations
{
	OP_READ_MEM = 0x801,
	OP_WRITE_MEM = 0x802,
	OP_MODULE_BASE = 0x803,
	OP_GET_PID = 0x804,
};

#endif