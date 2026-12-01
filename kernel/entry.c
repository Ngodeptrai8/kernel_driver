#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/capability.h>
#include <linux/cred.h>
#include <linux/string.h>
#include "comm.h"
#include "memory.h"
#include "process.h"

#define DEVICE_NAME "ngotranmods"

static DEFINE_MUTEX(driver_mutex);

static int dispatch_open(struct inode *node, struct file *file)
{
	if (!capable(CAP_SYS_ADMIN) || !uid_eq(current_euid(), GLOBAL_ROOT_UID)) {
		return -EPERM;
	}

	if (!mutex_trylock(&driver_mutex)) {
		return -EBUSY;
	}
	return 0;
}

static int dispatch_close(struct inode *node, struct file *file)
{
	mutex_unlock(&driver_mutex);
	return 0;
}

static long dispatch_ioctl(struct file *const file, unsigned int const cmd, unsigned long const arg)
{
	if (!capable(CAP_SYS_ADMIN)) {
		return -EPERM;
	}

	switch (cmd)
	{
	case OP_READ_MEM:
	{
		struct CopyMemory cm;
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)) != 0) {
			return -EFAULT;
		}
		return readwrite_process_memory(cm.pid, cm.addr, cm.buffer, cm.size, false);
	}
	case OP_WRITE_MEM:
	{
		struct CopyMemory cm;
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)) != 0) {
			return -EFAULT;
		}
		return readwrite_process_memory(cm.pid, cm.addr, cm.buffer, cm.size, true);
	}
	case OP_MODULE_BASE:
	{
		struct ModuleBase mb;
		char name[ARC_PATH_MAX];
		long copied;

		if (copy_from_user(&mb, (void __user *)arg, sizeof(mb)) != 0) {
			return -EFAULT;
		}
		if (!mb.name) {
			return -EINVAL;
		}

		copied = strncpy_from_user(name, (const char __user *)mb.name, sizeof(name) - 1);
		if (copied < 0) {
			return -EFAULT;
		}
		name[copied] = '\0';

		mb.base = get_module_base(mb.pid, name);
		if (copy_to_user((void __user *)arg, &mb, sizeof(mb)) != 0) {
			return -EFAULT;
		}
		break;
	}
	case OP_GET_PID:
	{
		struct ProcessPid pp;
		char name[ARC_PATH_MAX];
		long copied;

		if (copy_from_user(&pp, (void __user *)arg, sizeof(pp)) != 0) {
			return -EFAULT;
		}
		if (!pp.name) {
			return -EINVAL;
		}

		copied = strncpy_from_user(name, (const char __user *)pp.name, sizeof(name) - 1);
		if (copied < 0) {
			return -EFAULT;
		}
		if (copied == 0) {
			pp.pid = 0;
		} else {
			name[copied] = '\0';
			pp.pid = get_process_pid(name);
		}

		if (copy_to_user((void __user *)arg, &pp, sizeof(pp)) != 0) {
			return -EFAULT;
		}
		break;
	}
	default:
		return -EINVAL;
	}
	return 0;
}

static struct file_operations dispatch_functions = {
	.owner = THIS_MODULE,
	.open = dispatch_open,
	.release = dispatch_close,
	.unlocked_ioctl = dispatch_ioctl,
};

static struct miscdevice misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = DEVICE_NAME,
	.fops = &dispatch_functions,
};

int __init memkernel_entry(void)
{
	return misc_register(&misc);
}

void __exit memkernel_unload(void)
{
	misc_deregister(&misc);
}

module_init(memkernel_entry);
module_exit(memkernel_unload);

MODULE_DESCRIPTION("Linux Kernel.");
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Linux");