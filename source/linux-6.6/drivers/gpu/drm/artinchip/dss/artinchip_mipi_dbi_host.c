// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */
#include <linux/device.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>

#include <drm/display/drm_dsc.h>
#include <drm/drm_print.h>

#include <video/mipi_display.h>

#include <drm/artinchip_mipi_dbi_host.h>

static int mipi_dbi_device_match(struct device *dev, struct device_driver *drv)
{
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);

	/* attempt OF style match */
	if (of_driver_match_device(dev, drv))
		return 1;

	/* compare dbi device and driver names */
	if (!strcmp(dbi->name, drv->name))
		return 1;

	return 0;
}

static int mipi_dbi_uevent(const struct device *dev, struct kobj_uevent_env *env)
{
	const struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);
	int err;

	err = of_device_uevent_modalias(dev, env);
	if (err != -ENODEV)
		return err;

	add_uevent_var(env, "MODALIAS=%s%s", MIPI_DBI_MODULE_PREFIX,
		       dbi->name);

	return 0;
}

static const struct dev_pm_ops mipi_dbi_device_pm_ops = {
	.runtime_suspend = pm_generic_runtime_suspend,
	.runtime_resume = pm_generic_runtime_resume,
	.suspend = pm_generic_suspend,
	.resume = pm_generic_resume,
	.freeze = pm_generic_freeze,
	.thaw = pm_generic_thaw,
	.poweroff = pm_generic_poweroff,
	.restore = pm_generic_restore,
};

static struct bus_type mipi_dbi_bus_type = {
	.name = "mipi-dbi",
	.match = mipi_dbi_device_match,
	.uevent = mipi_dbi_uevent,
	.pm = &mipi_dbi_device_pm_ops,
};

/**
 * of_find_mipi_dbi_device_by_node() - find the MIPI DBI device matching a
 *    device tree node
 * @np: device tree node
 *
 * Return: A pointer to the MIPI DBI device corresponding to @np or NULL if no
 *    such device exists (or has not been registered yet).
 */
struct mipi_dbi_device *of_find_mipi_dbi_device_by_node(struct device_node *np)
{
	struct device *dev;

	dev = bus_find_device_by_of_node(&mipi_dbi_bus_type, np);

	return dev ? to_mipi_dbi_device(dev) : NULL;
}
EXPORT_SYMBOL(of_find_mipi_dbi_device_by_node);

static void mipi_dbi_dev_release(struct device *dev)
{
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);

	of_node_put(dev->of_node);
	kfree(dbi);
}

static const struct device_type mipi_dbi_device_type = {
	.release = mipi_dbi_dev_release,
};

static struct mipi_dbi_device *mipi_dbi_device_alloc(struct mipi_dbi_host *host)
{
	struct mipi_dbi_device *dbi;

	dbi = kzalloc(sizeof(*dbi), GFP_KERNEL);
	if (!dbi)
		return ERR_PTR(-ENOMEM);

	dbi->host = host;
	dbi->dev.bus = &mipi_dbi_bus_type;
	dbi->dev.parent = host->dev;
	dbi->dev.type = &mipi_dbi_device_type;

	device_initialize(&dbi->dev);

	return dbi;
}

static int mipi_dbi_device_add(struct mipi_dbi_device *dbi)
{
	struct mipi_dbi_host *host = dbi->host;

	dev_set_name(&dbi->dev, "%s", dev_name(host->dev));

	return device_add(&dbi->dev);
}

#if IS_ENABLED(CONFIG_OF)
static struct mipi_dbi_device *
of_mipi_dbi_device_add(struct mipi_dbi_host *host, struct device_node *node)
{
	struct mipi_dbi_device_info info = { };
	int ret;
	u32 reg;

	if (of_alias_from_compatible(node, info.type, sizeof(info.type)) < 0) {
		drm_err(host, "modalias failure on %pOF\n", node);
		return ERR_PTR(-EINVAL);
	}

	ret = of_property_read_u32(node, "reg", &reg);
	if (ret) {
		drm_err(host, "device node %pOF has no valid reg property: %d\n",
			node, ret);
		return ERR_PTR(-EINVAL);
	}

	info.node = of_node_get(node);

	return mipi_dbi_device_register_full(host, &info);
}
#else
static struct mipi_dbi_device *
of_mipi_dbi_device_add(struct mipi_dbi_host *host, struct device_node *node)
{
	return ERR_PTR(-ENODEV);
}
#endif

/**
 * mipi_dbi_device_register_full - create a MIPI DBI device
 * @host: dbi host to which this device is connected
 * @info: pointer to template containing dbi device information
 *
 * Create a MIPI DBI device by using the device information provided by
 * mipi_dbi_device_info template
 *
 * Returns:
 * A pointer to the newly created MIPI DBI device, or, a pointer encoded
 * with an error
 */
struct mipi_dbi_device *
mipi_dbi_device_register_full(struct mipi_dbi_host *host,
			      const struct mipi_dbi_device_info *info)
{
	struct mipi_dbi_device *dbi;
	int ret;

	if (!info) {
		drm_err(host, "invalid mipi_dbi_device_info pointer\n");
		return ERR_PTR(-EINVAL);
	}

	dbi = mipi_dbi_device_alloc(host);
	if (IS_ERR(dbi)) {
		drm_err(host, "failed to allocate dbi device %ld\n",
			PTR_ERR(dbi));
		return dbi;
	}

	device_set_node(&dbi->dev, of_fwnode_handle(info->node));
	strscpy(dbi->name, info->type, sizeof(dbi->name));

	ret = mipi_dbi_device_add(dbi);
	if (ret) {
		drm_err(host, "failed to add dbi device %d\n", ret);
		kfree(dbi);
		return ERR_PTR(ret);
	}

	return dbi;
}
EXPORT_SYMBOL(mipi_dbi_device_register_full);

/**
 * mipi_dbi_device_unregister - unregister MIPI DBI device
 * @dbi: dbi peripheral device
 */
void mipi_dbi_device_unregister(struct mipi_dbi_device *dbi)
{
	device_unregister(&dbi->dev);
}
EXPORT_SYMBOL(mipi_dbi_device_unregister);

static void devm_mipi_dbi_device_unregister(void *arg)
{
	struct mipi_dbi_device *dbi = arg;

	mipi_dbi_device_unregister(dbi);
}

/**
 * devm_mipi_dbi_device_register_full - create a managed MIPI DBI device
 * @dev: device to tie the mipi-dbi device lifetime to
 * @host: dbi host to which this device is connected
 * @info: pointer to template containing dbi device information
 *
 * Create a MIPI DBI device by using the device information provided by
 * mipi_dbi_device_info template
 *
 * This is the managed version of mipi_dbi_device_register_full() which
 * automatically calls mipi_dbi_device_unregister() when @dev is
 * unbound.
 *
 * Returns:
 * A pointer to the newly created MIPI DBI device, or, a pointer encoded
 * with an error
 */
struct mipi_dbi_device *
devm_mipi_dbi_device_register_full(struct device *dev,
				   struct mipi_dbi_host *host,
				   const struct mipi_dbi_device_info *info)
{
	struct mipi_dbi_device *dbi;
	int ret;

	dbi = mipi_dbi_device_register_full(host, info);
	if (IS_ERR(dbi))
		return dbi;

	ret = devm_add_action_or_reset(dev,
				       devm_mipi_dbi_device_unregister,
				       dbi);
	if (ret)
		return ERR_PTR(ret);

	return dbi;
}
EXPORT_SYMBOL_GPL(devm_mipi_dbi_device_register_full);

static DEFINE_MUTEX(host_lock);
static LIST_HEAD(host_list);

/**
 * of_find_mipi_dbi_host_by_node() - find the MIPI DBI host matching a
 *				     device tree node
 * @node: device tree node
 *
 * Returns:
 * A pointer to the MIPI DBI host corresponding to @node or NULL if no
 * such device exists (or has not been registered yet).
 */
struct mipi_dbi_host *of_find_mipi_dbi_host_by_node(struct device_node *node)
{
	struct mipi_dbi_host *host;

	mutex_lock(&host_lock);

	list_for_each_entry(host, &host_list, list) {
		if (host->dev->of_node == node) {
			mutex_unlock(&host_lock);
			return host;
		}
	}

	mutex_unlock(&host_lock);

	return NULL;
}
EXPORT_SYMBOL(of_find_mipi_dbi_host_by_node);

int mipi_dbi_host_register(struct mipi_dbi_host *host)
{
	struct device_node *node;

	for_each_available_child_of_node(host->dev->of_node, node) {
		/* skip nodes without reg property */
		if (!of_property_present(node, "reg"))
			continue;
		of_mipi_dbi_device_add(host, node);
	}

	mutex_lock(&host_lock);
	list_add_tail(&host->list, &host_list);
	mutex_unlock(&host_lock);

	return 0;
}
EXPORT_SYMBOL(mipi_dbi_host_register);

static int mipi_dbi_remove_device_fn(struct device *dev, void *priv)
{
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);

	if (dbi->attached)
		mipi_dbi_detach(dbi);
	mipi_dbi_device_unregister(dbi);

	return 0;
}

void mipi_dbi_host_unregister(struct mipi_dbi_host *host)
{
	device_for_each_child(host->dev, NULL, mipi_dbi_remove_device_fn);

	mutex_lock(&host_lock);
	list_del_init(&host->list);
	mutex_unlock(&host_lock);
}
EXPORT_SYMBOL(mipi_dbi_host_unregister);

/**
 * mipi_dbi_attach - attach a dbi device to its dbi host
 * @dbi: dbi peripheral
 */
int mipi_dbi_attach(struct mipi_dbi_device *dbi)
{
	const struct mipi_dbi_host_ops *ops = dbi->host->ops;
	int ret;

	if (!ops || !ops->attach)
		return -ENOSYS;

	ret = ops->attach(dbi->host, dbi);
	if (ret)
		return ret;

	dbi->attached = true;

	return 0;
}
EXPORT_SYMBOL(mipi_dbi_attach);

/**
 * mipi_dbi_detach - detach a dbi device from its dbi host
 * @dbi: dbi peripheral
 */
int mipi_dbi_detach(struct mipi_dbi_device *dbi)
{
	const struct mipi_dbi_host_ops *ops = dbi->host->ops;

	if (WARN_ON(!dbi->attached))
		return -EINVAL;

	if (!ops || !ops->detach)
		return -ENOSYS;

	dbi->attached = false;

	return ops->detach(dbi->host, dbi);
}
EXPORT_SYMBOL(mipi_dbi_detach);

static void devm_mipi_dbi_detach(void *arg)
{
	struct mipi_dbi_device *dbi = arg;

	mipi_dbi_detach(dbi);
}

/**
 * devm_mipi_dbi_attach - Attach a mipi-dbi device to its dbi Host
 * @dev: device to tie the mipi-dbi device attachment lifetime to
 * @dbi: dbi peripheral
 *
 * This is the managed version of mipi_dbi_attach() which automatically
 * calls mipi_dbi_detach() when @dev is unbound.
 *
 * Returns:
 * 0 on success, a negative error code on failure.
 */
int devm_mipi_dbi_attach(struct device *dev,
			 struct mipi_dbi_device *dbi)
{
	int ret;

	ret = mipi_dbi_attach(dbi);
	if (ret)
		return ret;

	ret = devm_add_action_or_reset(dev, devm_mipi_dbi_detach, dbi);
	if (ret)
		return ret;

	return 0;
}
EXPORT_SYMBOL_GPL(devm_mipi_dbi_attach);

static ssize_t mipi_dbi_device_transfer(struct mipi_dbi_device *dbi,
					struct mipi_dbi_msg *msg)
{
	const struct mipi_dbi_host_ops *ops = dbi->host->ops;

	if (!ops || !ops->transfer)
		return -ENOSYS;

	return ops->transfer(dbi->host, msg);
}

/**
 * mipi_dbi_write_buffer() - transmit a DCS command with payload
 * @dbi: dbi peripheral device
 * @data: buffer containing data to be transmitted
 * @len: size of transmission buffer
 *
 * This function will automatically choose the right data type depending on
 * the command payload length.
 *
 * Return: The number of bytes successfully transmitted or a negative error
 * code on failure.
 */
ssize_t mipi_dbi_write_buffer(struct mipi_dbi_device *dbi,
				  const void *data, size_t len)
{
	struct mipi_dbi_msg msg = {
		.buf = data,
		.len = len
	};

	return mipi_dbi_device_transfer(dbi, &msg);
}
EXPORT_SYMBOL(mipi_dbi_write_buffer);

static int mipi_dbi_drv_probe(struct device *dev)
{
	struct mipi_dbi_driver *drv = to_mipi_dbi_driver(dev->driver);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);

	return drv->probe(dbi);
}

static int mipi_dbi_drv_remove(struct device *dev)
{
	struct mipi_dbi_driver *drv = to_mipi_dbi_driver(dev->driver);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);

	drv->remove(dbi);

	return 0;
}

static void mipi_dbi_drv_shutdown(struct device *dev)
{
	struct mipi_dbi_driver *drv = to_mipi_dbi_driver(dev->driver);
	struct mipi_dbi_device *dbi = to_mipi_dbi_device(dev);

	drv->shutdown(dbi);
}

/**
 * mipi_dbi_driver_register_full() - register a driver for dbi devices
 * @drv: dbi driver structure
 * @owner: owner module
 *
 * Return: 0 on success or a negative error code on failure.
 */
int mipi_dbi_driver_register_full(struct mipi_dbi_driver *drv,
				  struct module *owner)
{
	drv->driver.bus = &mipi_dbi_bus_type;
	drv->driver.owner = owner;

	if (drv->probe)
		drv->driver.probe = mipi_dbi_drv_probe;
	if (drv->remove)
		drv->driver.remove = mipi_dbi_drv_remove;
	if (drv->shutdown)
		drv->driver.shutdown = mipi_dbi_drv_shutdown;

	return driver_register(&drv->driver);
}
EXPORT_SYMBOL(mipi_dbi_driver_register_full);

/**
 * mipi_dbi_driver_unregister() - unregister a driver for dbi devices
 * @drv: dbi driver structure
 *
 * Return: 0 on success or a negative error code on failure.
 */
void mipi_dbi_driver_unregister(struct mipi_dbi_driver *drv)
{
	driver_unregister(&drv->driver);
}
EXPORT_SYMBOL(mipi_dbi_driver_unregister);

static int __init mipi_dbi_bus_init(void)
{
	return bus_register(&mipi_dbi_bus_type);
}
postcore_initcall(mipi_dbi_bus_init);