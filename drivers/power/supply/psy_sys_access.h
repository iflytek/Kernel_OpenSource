#ifndef __PSY_SYS_ACCESS_H__
#define __PSY_SYS_ACCESS_H__

#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/vfs.h>
#include <linux/mount.h>
#include <linux/namei.h>
#include <linux/fs_struct.h>

#define VENDOR_DATA_MOUNT_DEV		"sda1"
#define VENDOR_DATA_PATH		"/mnt/vendor"
#define VENDOR_DRV_DATA_PATH		VENDOR_DATA_PATH "/drv_data"
#define BATTERY_CAP_FILE_PATH		VENDOR_DRV_DATA_PATH "/bat_cap"
#define BATTERY_CYCLE_FILE_PATH		VENDOR_DRV_DATA_PATH "/bat_cycle"

#define BATTERY_DATA_MAX_LENGTH_U16	8

static bool bat_sys_path_ready(const char* sys_path) {
	struct path path;
	struct path drv_data_path;
	struct file *file;
	struct dentry *dentry;
	//struct vfsmount *mnt;
	int ret = 0;

	/**check mount dir*/
	ret = kern_path(VENDOR_DATA_PATH, LOOKUP_FOLLOW, &path);
	if (ret) {
		pr_warn("%s dir not found, maybe have not mounted\n", VENDOR_DATA_PATH);
		return false;
	}
#if 0
	/* check mount point whether right*/
	mnt = path.mnt;
	if (!mnt || strcmp(mnt->mnt_sb->s_id, VENDOR_DATA_MOUNT_DEV) != 0) {
		path_put(&path);
		pr_info("Path %s have not mounted\n", VENDOR_DATA_PATH);
		return false;
	}
	pr_info("Path %s have mounted on %s\n", VENDOR_DATA_PATH, mnt->mnt_sb->s_id);
#endif
	path_put(&path);

	/** check file whether exist*/
	ret = kern_path(sys_path, LOOKUP_FOLLOW, &path);
	if (ret) {
		pr_info("File does not exist. Creating directory and file %s...\n", sys_path);

		/** check file dir*/
		ret = kern_path(VENDOR_DRV_DATA_PATH, LOOKUP_FOLLOW, &drv_data_path);
		if (ret) {
			pr_info("Create dir %s\n", VENDOR_DRV_DATA_PATH);
			dentry = kern_path_create(AT_FDCWD, VENDOR_DRV_DATA_PATH, &drv_data_path, 1);
			if (IS_ERR(dentry)) {
				pr_err("Cannot create dir %s\n", VENDOR_DRV_DATA_PATH);
				return false;
			}

			ret = vfs_mkdir(path.dentry->d_inode, dentry, 0755);
			if (ret) {
				pr_err("Failed to create directory %s: %d\n", path.dentry->d_iname, ret);
				done_path_create(&drv_data_path, dentry);
				return false;
			}

			done_path_create(&drv_data_path, dentry);
		} else
			path_put(&drv_data_path);

		/** open/create file */
		file = filp_open(sys_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (IS_ERR(file)) {
			pr_err("Failed to create/open file %s\n", sys_path);
			return false;
		}
		filp_close(file, NULL);
	} else
		path_put(&path);

	pr_info("File %s already ready\n", sys_path);

	return true;
}


static int read_u16_from_sys(const char* path, u16 *read_buf, const unsigned int len)
{
	struct file *file;
	mm_segment_t old_fs;
	u16 buf[BATTERY_DATA_MAX_LENGTH_U16] = {0};
	int ret;
	u16 sum = 0;
	int i = 0;

	old_fs = get_fs();
	set_fs(KERNEL_DS);

	file = filp_open(path, O_RDONLY, 0);
	if (IS_ERR(file)) {
		pr_err("Failed to open file on system for reading\n");
		set_fs(old_fs);
		return PTR_ERR(file);
	}

	/** read data and sum */
	ret = kernel_read(file, buf, (len + 1) * sizeof(u16), 0);
	if (ret < 0) {
		pr_err("Failed to read from file\n");
		filp_close(file, NULL);
		set_fs(old_fs);
		return ret;
	}
	filp_close(file, NULL);
	set_fs(old_fs);

	/** check sum */
	for (i = 0; i < len; i++) {
		sum +=buf[i];
	}
	if (sum != buf[len]) {
		pr_warn("Read data sum error: %d != %d\n",
			buf[len], sum);
		return -EINVAL;
	}

	for (i = 0; i < len; i++) {
		read_buf[i] = buf[i];
	}

	return ret;
}

static int write_u16_to_sys(const char* path, u16 *write_buf, const unsigned int len)
{
	struct file *file;
	mm_segment_t old_fs;
	u16 buf[BATTERY_DATA_MAX_LENGTH_U16] = {0};
	int ret;
	u16 sum = 0;
	int i = 0;

	if(NULL == write_buf) {
		pr_err("Write buffer is NULL!\n");
		return -EINVAL;
	}

	for (i = 0; i < len; i++) {
		buf[i] = write_buf[i];
		sum += buf[i];
	}
	buf[len] = sum;

	old_fs = get_fs();
	set_fs(KERNEL_DS);

	file = filp_open(path, O_WRONLY | O_TRUNC, 0);
	if (IS_ERR(file)) {
		pr_err("Failed to open file on system for writing\n");
		set_fs(old_fs);
		return PTR_ERR(file);
	}

	/** write data and sum */
	ret = kernel_write(file, buf, (len + 1) * sizeof(u16), 0);
	if (ret < 0) {
		pr_err("Failed to write to file\n");
		filp_close(file, NULL);
		set_fs(old_fs);
		return ret;
	}

	filp_close(file, NULL);
	set_fs(old_fs);

	pr_info("Data written to file successfully\n");

	return 0;
}

#endif /* __PSY_SYS_ACCESS_H__ */
