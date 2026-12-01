#ifndef MEMKERNEL_PROC_H
#define MEMKERNEL_PROC_H

#include <linux/kernel.h>
#include <linux/types.h>
#include "comm.h"

uintptr_t get_module_base(pid_t pid, char *name);
pid_t get_process_pid(const char *name);

#endif