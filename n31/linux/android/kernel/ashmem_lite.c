// SPDX-License-Identifier: GPL-2.0-only
/*
 * /dev/ashmem for old Android user space on Linux 6.18 (ashmem left
 * staging in 5.18, commit 721412ed3d81). Same ioctl numbers and the same
 * mmap rule as the last staging driver (shmem file, shared across the
 * processes that get the fd), but no unpinning: memory is never purged,
 * so PIN/UNPIN only answer "not purged". That is enough for Android 1.x to
 * 9 (property area, cursor windows, binder parcels, gralloc buffers).
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/mman.h>
#include <linux/module.h>
#include <linux/personality.h>
#include <linux/sched.h>
#include <linux/mutex.h>
#include <linux/shmem_fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define ASHMEM_NAME_LEN		256
#define ASHMEM_NAME_PREFIX	"dev/ashmem/"
#define ASHMEM_NAME_PREFIX_LEN	(sizeof(ASHMEM_NAME_PREFIX) - 1)
#define ASHMEM_FULL_NAME_LEN	(ASHMEM_NAME_LEN + ASHMEM_NAME_PREFIX_LEN)
#define ASHMEM_NOT_PURGED	0
#define ASHMEM_IS_PINNED	1
#define PROT_MASK		(PROT_EXEC | PROT_READ | PROT_WRITE)

struct ashmem_pin { __u32 offset, len; };
#define __ASHMEMIOC		0x77
#define ASHMEM_SET_NAME		_IOW(__ASHMEMIOC, 1, char[ASHMEM_NAME_LEN])
#define ASHMEM_GET_NAME		_IOR(__ASHMEMIOC, 2, char[ASHMEM_NAME_LEN])
#define ASHMEM_SET_SIZE		_IOW(__ASHMEMIOC, 3, size_t)
#define ASHMEM_GET_SIZE		_IO(__ASHMEMIOC, 4)
#define ASHMEM_SET_PROT_MASK	_IOW(__ASHMEMIOC, 5, unsigned long)
#define ASHMEM_GET_PROT_MASK	_IO(__ASHMEMIOC, 6)
#define ASHMEM_PIN		_IOW(__ASHMEMIOC, 7, struct ashmem_pin)
#define ASHMEM_UNPIN		_IOW(__ASHMEMIOC, 8, struct ashmem_pin)
#define ASHMEM_GET_PIN_STATUS	_IO(__ASHMEMIOC, 9)
#define ASHMEM_PURGE_ALL_CACHES	_IO(__ASHMEMIOC, 10)

struct ashmem_area {
	char name[ASHMEM_FULL_NAME_LEN];
	struct file *file;
	size_t size;
	unsigned long prot_mask;
};

static DEFINE_MUTEX(ashmem_mutex);

static int ashmem_open(struct inode *inode, struct file *file)
{
	struct ashmem_area *a = kzalloc(sizeof(*a), GFP_KERNEL);

	if (!a)
		return -ENOMEM;
	memcpy(a->name, ASHMEM_NAME_PREFIX, ASHMEM_NAME_PREFIX_LEN);
	a->prot_mask = PROT_MASK;
	file->private_data = a;
	return 0;
}

static int ashmem_release(struct inode *ignored, struct file *file)
{
	struct ashmem_area *a = file->private_data;

	if (a->file)
		fput(a->file);
	kfree(a);
	return 0;
}

static unsigned long calc_vm_may_flags(unsigned long prot)
{
	return _calc_vm_trans(prot, PROT_READ, VM_MAYREAD) |
	       _calc_vm_trans(prot, PROT_WRITE, VM_MAYWRITE) |
	       _calc_vm_trans(prot, PROT_EXEC, VM_MAYEXEC);
}

static int ashmem_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct ashmem_area *a = file->private_data;
	int ret = 0;

	mutex_lock(&ashmem_mutex);
	if (!a->size) {
		ret = -EINVAL;
		goto out;
	}
	if (vma->vm_end - vma->vm_start > PAGE_ALIGN(a->size)) {
		ret = -EINVAL;
		goto out;
	}
	if ((vma->vm_flags & ~calc_vm_prot_bits(a->prot_mask, 0)) &
	    calc_vm_prot_bits(PROT_MASK, 0)) {
		ret = -EPERM;
		goto out;
	}
	vm_flags_clear(vma, calc_vm_may_flags(~a->prot_mask));
	if (!a->file) {
		const char *name = a->name[ASHMEM_NAME_PREFIX_LEN] ? a->name : ASHMEM_NAME_PREFIX "none";
		struct file *f = shmem_file_setup(name, a->size, vma->vm_flags);

		if (IS_ERR(f)) {
			ret = PTR_ERR(f);
			goto out;
		}
		a->file = f;
	}
	get_file(a->file);
	if (vma->vm_flags & VM_SHARED) {
		ret = shmem_zero_setup(vma);
		if (ret) {
			fput(a->file);
			goto out;
		}
	} else {
		vma_set_anonymous(vma);
	}
	vma_set_file(vma, a->file);
	fput(a->file);
out:
	mutex_unlock(&ashmem_mutex);
	return ret;
}

static long ashmem_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct ashmem_area *a = file->private_data;
	char name[ASHMEM_NAME_LEN];
	long ret = 0;

	switch (cmd) {
	case ASHMEM_SET_NAME:
		if (strncpy_from_user(name, (char __user *)arg, sizeof(name)) < 0)
			return -EFAULT;
		name[ASHMEM_NAME_LEN - 1] = 0;
		mutex_lock(&ashmem_mutex);
		if (a->file)
			ret = -EINVAL;
		else
			strscpy(a->name + ASHMEM_NAME_PREFIX_LEN, name, ASHMEM_NAME_LEN);
		mutex_unlock(&ashmem_mutex);
		return ret;
	case ASHMEM_GET_NAME:
		mutex_lock(&ashmem_mutex);
		strscpy(name, a->name[ASHMEM_NAME_PREFIX_LEN] ?
			a->name + ASHMEM_NAME_PREFIX_LEN : "dev/ashmem", sizeof(name));
		mutex_unlock(&ashmem_mutex);
		return copy_to_user((void __user *)arg, name, strlen(name) + 1) ? -EFAULT : 0;
	case ASHMEM_SET_SIZE:
		mutex_lock(&ashmem_mutex);
		if (a->file)
			ret = -EINVAL;
		else
			a->size = (size_t)arg;
		mutex_unlock(&ashmem_mutex);
		return ret;
	case ASHMEM_GET_SIZE:
		return a->size;
	case ASHMEM_SET_PROT_MASK:
		mutex_lock(&ashmem_mutex);
		if ((a->prot_mask & arg) != arg) {	/* only take bits away */
			ret = -EINVAL;
		} else {
			/*
			 * As the staging driver: Android 1.x binaries run with
			 * READ_IMPLIES_EXEC (no PT_GNU_STACK), so their PROT_READ
			 * maps ask for exec too (the property area in every
			 * process after init's PROT_READ mask).
			 */
			if ((arg & PROT_READ) && (current->personality & READ_IMPLIES_EXEC))
				arg |= PROT_EXEC;
			a->prot_mask = arg;
		}
		mutex_unlock(&ashmem_mutex);
		return ret;
	case ASHMEM_GET_PROT_MASK:
		return a->prot_mask;
	case ASHMEM_PIN:
	case ASHMEM_UNPIN:
		return ASHMEM_NOT_PURGED;
	case ASHMEM_GET_PIN_STATUS:
		return ASHMEM_IS_PINNED;
	case ASHMEM_PURGE_ALL_CACHES:
		return 0;
	}
	return -ENOTTY;
}

static const struct file_operations ashmem_fops = {
	.owner = THIS_MODULE,
	.open = ashmem_open,
	.release = ashmem_release,
	.mmap = ashmem_mmap,
	.unlocked_ioctl = ashmem_ioctl,
	.compat_ioctl = ashmem_ioctl,
};

static struct miscdevice ashmem_misc = {
	.minor = 51,	/* see binder.c: fixed minors 50-56 */
	.name = "ashmem",
	.fops = &ashmem_fops,
	.mode = 0666,
};

static int __init ashmem_lite_init(void)
{
	return misc_register(&ashmem_misc);
}
device_initcall(ashmem_lite_init);
