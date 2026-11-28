// SPDX-License-Identifier: GPL-2.0
/*
 * Samsung Modem Interface (MIF) character bridge over MT6765 CCCI ports.
 * Exposes /dev/umts_boot0, /dev/umts_ipc0, /dev/umts_ipc1, /dev/umts_router,
 * and /proc/simslot_count for Samsung RIL userspace blobs on Linux 7.3.6.
 */

#include <linux/atomic.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/ioctl.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/proc_fs.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/slab.h>

#include "ccci_core.h"
#include "ccci_fsm.h"
#include "mtk_ccci_main.h"
#include "port_proxy.h"
#include "port_t.h"

#define IOCTL_MODEM_RESET		_IO('o', 0x21)
#define IOCTL_MODEM_STATUS		_IO('o', 0x27)
#define IOCTL_MODEM_FORCE_CRASH_EXIT	_IO('o', 0x34)

enum mif_modem_state {
	MIF_STATE_OFFLINE = 0,
	MIF_STATE_CRASH_RESET,
	MIF_STATE_CRASH_EXIT,
	MIF_STATE_BOOTING,
	MIF_STATE_ONLINE,
};

enum mif_sim_mode {
	MIF_SIM_NONE = 0,
	MIF_SIM_SINGLE,
	MIF_SIM_DUAL,
	MIF_SIM_TRIPLE,
};

struct mif_io_device {
	const char *name;
	u32 minor;
	struct miscdevice miscdev;
};

#define to_mif_iodev(misc) container_of(misc, struct mif_io_device, miscdev)

static const struct file_operations *ccci_port_ops;

static int mif_misc_open(struct inode *inode, struct file *file)
{
	struct mif_io_device *iod = to_mif_iodev(file->private_data);
	struct port_t *port;

	port = port_get_by_minor(MD_SYS1, iod->minor);
	if (!port) {
		pr_err("mif: open %s minor=%u: port not ready\n",
		       iod->name, iod->minor);
		return -ENODEV;
	}

	atomic_inc(&port->usage_cnt);
	file->private_data = port;
	nonseekable_open(inode, file);
	port_user_register(port);

	return 0;
}

static int mif_misc_release(struct inode *inode, struct file *filp)
{
	if (!ccci_port_ops || !ccci_port_ops->release)
		return 0;

	return ccci_port_ops->release(inode, filp);
}

static ssize_t mif_misc_read(struct file *filp, char __user *buf,
			     size_t count, loff_t *fpos)
{
	if (!ccci_port_ops || !ccci_port_ops->read)
		return -ENODEV;

	return ccci_port_ops->read(filp, buf, count, fpos);
}

static ssize_t mif_misc_write(struct file *filp, const char __user *data,
			      size_t count, loff_t *fpos)
{
	if (!ccci_port_ops || !ccci_port_ops->write)
		return -ENODEV;

	return ccci_port_ops->write(filp, data, count, fpos);
}

static __poll_t mif_misc_poll(struct file *filp,
			      struct poll_table_struct *wait)
{
	struct port_t *port = filp->private_data;
	int md_state;
	__poll_t mask;

	if (!ccci_port_ops || !ccci_port_ops->poll)
		return 0;

	mask = ccci_port_ops->poll(filp, wait);
	if (!port || (port->rx_ch != CCCI_RIL_IPC0_RX &&
		      port->rx_ch != CCCI_RIL_IPC1_RX))
		return mask;

	md_state = ccci_fsm_get_md_state(port->md_id);
	switch (md_state) {
	case GATED:
	case BOOT_WAITING_FOR_HS2:
	case RESET:
	case EXCEPTION:
		if (port->md_state_changed) {
			port->md_state_changed = 0;
			mask |= EPOLLHUP;
		}
		break;
	default:
		break;
	}

	return mask;
}

static long mif_misc_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct port_t *port = filp->private_data;
	int md_state;

	if (!ccci_port_ops || !ccci_port_ops->unlocked_ioctl || !port)
		return -ENODEV;

	md_state = ccci_fsm_get_md_state(port->md_id);

	switch (cmd) {
	case IOCTL_MODEM_STATUS:
		switch (md_state) {
		case GATED:
		case RESET:
			return MIF_STATE_OFFLINE;
		case BOOT_WAITING_FOR_HS2:
			return MIF_STATE_BOOTING;
		case READY:
			return MIF_STATE_ONLINE;
		case EXCEPTION:
			return MIF_STATE_CRASH_EXIT;
		default:
			return ccci_port_ops->unlocked_ioctl(filp,
					CCCI_IOC_GET_MD_STATE, arg);
		}
	case IOCTL_MODEM_FORCE_CRASH_EXIT:
		return ccci_port_ops->unlocked_ioctl(filp,
				CCCI_IOC_FORCE_MD_ASSERT, arg);
	case IOCTL_MODEM_RESET:
		if (md_state == EXCEPTION)
			return 0;
		return ccci_port_ops->unlocked_ioctl(filp,
				CCCI_IOC_MD_RESET, arg);
	case CCCI_IOC_ENTER_DEEP_FLIGHT_ENHANCED:
	case CCCI_IOC_LEAVE_DEEP_FLIGHT_ENHANCED:
		return ccci_port_ops->unlocked_ioctl(filp, cmd, arg);
	default:
		return ccci_port_ops->unlocked_ioctl(filp, cmd, arg);
	}
}

static const struct file_operations mif_io_fops = {
	.owner = THIS_MODULE,
	.open = mif_misc_open,
	.release = mif_misc_release,
	.poll = mif_misc_poll,
	.unlocked_ioctl = mif_misc_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
	.write = mif_misc_write,
	.read = mif_misc_read,
};

static int simslot_count_show(struct seq_file *m, void *v)
{
	unsigned long mode = (unsigned long)m->private;

	seq_printf(m, "%lu\n", mode);
	return 0;
}

static int simslot_count_open(struct inode *inode, struct file *file)
{
	return single_open(file, simslot_count_show, pde_data(inode));
}

static const struct proc_ops simslot_count_ops = {
	.proc_open = simslot_count_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static void mif_create_simslot_proc(struct device *dev)
{
	enum mif_sim_mode mode = MIF_SIM_DUAL;
	struct gpio_desc *ds_det;

	ds_det = devm_gpiod_get_optional(dev, "mif,ds-det", GPIOD_IN);
	if (IS_ERR(ds_det))
		dev_warn(dev, "failed to get ds-det gpio (%ld), defaulting dual-SIM\n",
			 PTR_ERR(ds_det));
	else if (ds_det && gpiod_get_value_cansleep(ds_det) > 0)
		mode = MIF_SIM_SINGLE;

	if (!proc_create_data("simslot_count", 0444, NULL, &simslot_count_ops,
			      (void *)(unsigned long)mode))
		dev_warn(dev, "failed to create /proc/simslot_count\n");
}

static int samsung_mif_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *iodevs_np, *child;
	struct mif_io_device *iodevs;
	u32 num_iodevs = 0;
	int i = 0, ret;

	if (!dev->of_node)
		return -EINVAL;

	of_property_read_u32(dev->of_node, "mif,num_iodevs", &num_iodevs);
	iodevs_np = of_get_child_by_name(dev->of_node, "iodevs");
	if (!iodevs_np)
		return -EINVAL;

	if (!num_iodevs)
		num_iodevs = of_get_child_count(iodevs_np);
	if (!num_iodevs) {
		of_node_put(iodevs_np);
		return -EINVAL;
	}

	iodevs = devm_kcalloc(dev, num_iodevs, sizeof(*iodevs), GFP_KERNEL);
	if (!iodevs) {
		of_node_put(iodevs_np);
		return -ENOMEM;
	}

	ccci_port_ops = ccci_get_port_char_ops();

	for_each_child_of_node(iodevs_np, child) {
		struct mif_io_device *iod;

		if (i >= num_iodevs) {
			of_node_put(child);
			break;
		}
		iod = &iodevs[i];
		if (of_property_read_string(child, "iod,name", &iod->name) ||
		    of_property_read_u32(child, "iod,minor", &iod->minor)) {
			of_node_put(child);
			of_node_put(iodevs_np);
			return -EINVAL;
		}

		iod->miscdev.minor = MISC_DYNAMIC_MINOR;
		iod->miscdev.name = iod->name;
		iod->miscdev.fops = &mif_io_fops;
		ret = misc_register(&iod->miscdev);
		if (ret) {
			dev_err(dev, "misc_register(%s) failed: %d\n",
				iod->name, ret);
			while (--i >= 0)
				misc_deregister(&iodevs[i].miscdev);
			of_node_put(child);
			of_node_put(iodevs_np);
			return ret;
		}
		i++;
	}
	of_node_put(iodevs_np);

	mif_create_simslot_proc(dev);
	dev_info(dev, "registered %d Samsung MIF IPC devices\n", i);
	return 0;
}

static const struct of_device_id samsung_mif_match[] = {
	{ .compatible = "sec_modem,modem_pdata", },
	{},
};
MODULE_DEVICE_TABLE(of, samsung_mif_match);

static struct platform_driver samsung_mif_driver = {
	.probe = samsung_mif_probe,
	.driver = {
		.name = "samsung_mif",
		.of_match_table = samsung_mif_match,
	},
};

int samsung_mif_init(void)
{
	return platform_driver_register(&samsung_mif_driver);
}
