#include "process.h"
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/highmem.h>
#include <linux/string.h>
#include <linux/version.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 11, 0)
#include <linux/sched/mm.h>
#include <linux/sched/task.h>
#endif

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0))
#include <linux/mmap_lock.h>
#define MM_READ_LOCK(mm) mmap_read_lock(mm);
#define MM_READ_UNLOCK(mm) mmap_read_unlock(mm);
#else
#include <linux/rwsem.h>
#define MM_READ_LOCK(mm) down_read(&(mm)->mmap_sem);
#define MM_READ_UNLOCK(mm) up_read(&(mm)->mmap_sem);
#endif

static bool read_cmdline_nofault(struct task_struct *task, char *out, size_t out_sz)
{
	struct mm_struct *mm;
	unsigned long arg_start, arg_end, pos, end;
	size_t written = 0;

	if (!out || out_sz < 2) {
		return false;
	}

	mm = get_task_mm(task);
	if (!mm) {
		return false;
	}

	MM_READ_LOCK(mm);
	arg_start = mm->arg_start;
	arg_end = mm->arg_end;

	if (arg_end <= arg_start || arg_start == 0) {
		MM_READ_UNLOCK(mm);
		mmput(mm);
		return false;
	}

	end = arg_end;
	if (end - arg_start >= out_sz) {
		end = arg_start + out_sz - 1;
	}

	pos = arg_start;

	while (pos < end) {
		struct page *page = NULL;
		void *kaddr;
		unsigned long offset = pos & ~PAGE_MASK;
		size_t chunk = min_t(size_t, PAGE_SIZE - offset, end - pos);
		int got;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 5, 0)
		got = get_user_pages_remote(mm, pos, 1, FOLL_NOFAULT, &page, NULL);
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(5, 9, 0)
		got = get_user_pages_remote(mm, pos, 1, FOLL_NOFAULT, &page, NULL, NULL);
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(4, 10, 0)
		got = get_user_pages_remote(task, mm, pos, 1, FOLL_NOFAULT, &page, NULL, NULL);
#else
		got = get_user_pages_remote(task, mm, pos, 1, FOLL_NOFAULT, 0, &page, NULL);
#endif
		if (got <= 0 || !page) {
			break;
		}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 11, 0)
		kaddr = kmap_local_page(page);
		memcpy(out + written, (char *)kaddr + offset, chunk);
		kunmap_local(kaddr);
#else
		kaddr = kmap_atomic(page);
		memcpy(out + written, (char *)kaddr + offset, chunk);
		kunmap_atomic(kaddr);
#endif
		put_page(page);

		written += chunk;
		pos += chunk;

		if (memchr(out + (written - chunk), '\0', chunk) != NULL) {
			break;
		}
	}

	MM_READ_UNLOCK(mm);
	mmput(mm);

	if (written == 0) {
		return false;
	}

	out[written] = '\0';
	return true;
}

static bool task_matches_name(struct task_struct *task, const char *name)
{
	char cmd[ARC_PATH_MAX];

	if (strncmp(task->comm, name, TASK_COMM_LEN - 1) == 0 &&
	    strlen(name) < TASK_COMM_LEN) {
		return true;
	}

	if (read_cmdline_nofault(task, cmd, sizeof(cmd))) {
		if (strcmp(cmd, name) == 0) {
			return true;
		}
	}

	return false;
}

pid_t get_process_pid(const char *name)
{
	struct task_struct *task;
	pid_t result = 0;

	if (!name || name[0] == '\0') {
		return 0;
	}

	rcu_read_lock();
	for_each_process(task) {
		if (!task) {
			continue;
		}

		if ((task->flags & PF_KTHREAD) || (task->flags & PF_EXITING)) {
			continue;
		}

		if (!thread_group_leader(task)) {
			continue;
		}

		if (!get_task_struct(task)) {
			continue;
		}
		rcu_read_unlock();

		if (task_matches_name(task, name)) {
			result = task_tgid_nr(task);
			put_task_struct(task);
			return result;
		}

		put_task_struct(task);
		rcu_read_lock();
	}
	rcu_read_unlock();

	return 0;
}

uintptr_t get_module_base(pid_t pid, char *name)
{
	struct pid *pid_struct;
	struct task_struct *task;
	struct mm_struct *mm;
	struct vm_area_struct *vma;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0))
	struct vma_iterator vmi;
#endif
	uintptr_t module_base = 0;

	if (pid <= 0 || !name || name[0] == '\0') {
		return 0;
	}

	pid_struct = find_get_pid(pid);
	if (!pid_struct) {
		return 0;
	}
	task = get_pid_task(pid_struct, PIDTYPE_PID);
	put_pid(pid_struct);
	if (!task) {
		return 0;
	}
	mm = get_task_mm(task);
	put_task_struct(task);
	if (!mm) {
		return 0;
	}

	MM_READ_LOCK(mm);

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 1, 0))
	vma_iter_init(&vmi, mm, 0);
	for_each_vma(vmi, vma)
#else
	for (vma = mm->mmap; vma; vma = vma->vm_next)
#endif
	{
		char buf[ARC_PATH_MAX];
		char *path_nm = "";

		if (vma->vm_file) {
			if (vma->vm_pgoff != 0 || !(vma->vm_flags & VM_READ) || (vma->vm_flags & VM_WRITE)) {
				continue;
			}

			path_nm = file_path(vma->vm_file, buf, ARC_PATH_MAX - 1);
			if (IS_ERR(path_nm)) {
				continue;
			}

			if (path_nm[0] != '/' || strstr(path_nm, " (deleted)")) {
				continue;
			}

			if (!strcmp(kbasename(path_nm), name)) {
				bool has_exec = (vma->vm_flags & VM_EXEC) != 0;
				if (!has_exec) {
					struct vm_area_struct *nvma = find_vma(mm, vma->vm_end);
					int lookahead = 0;
					while (nvma && lookahead < 6) {
						if (nvma->vm_file) {
							if (file_inode(nvma->vm_file) != file_inode(vma->vm_file) ||
							    nvma->vm_pgoff == 0) {
								break;
							}
							if (nvma->vm_flags & VM_EXEC) {
								has_exec = true;
								break;
							}
						}
						nvma = find_vma(mm, nvma->vm_end);
						lookahead++;
					}
				}
				if (has_exec) {
					module_base = vma->vm_start;
					break;
				}
			}
		}
	}

	MM_READ_UNLOCK(mm);
	mmput(mm);
	return module_base;
}