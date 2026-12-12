/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __ARTINCHIP_MIPI_DBI_HOST_H__
#define __ARTINCHIP_MIPI_DBI_HOST_H__

#include <linux/device.h>

struct mipi_dbi_host;
struct mipi_dbi_device;

/**
 * ArtInChip DBI mode and format
 */
enum artinchip_dbi_mode {
	I8080 = 0x2,
	SPI = 0x3
};

enum artinchip_dbi_i8080_format {
	I8080_RGB565_8BIT,
	I8080_RGB666_8BIT,
	I8080_RGB666_9BIT,
	I8080_RGB666_16BIT_3CYCLE,
	I8080_RGB666_16BIT_2CYCLE,
	I8080_RGB565_16BIT,
	I8080_RGB666_18BIT,
	I8080_RGB888_24BIT
};

enum artinchip_dbi_spi_format {
	SPI_3LINE_RGB565,
	SPI_3LINE_RGB666,
	SPI_3LINE_RGB888,
	SPI_4LINE_RGB565,
	SPI_4LINE_RGB666,
	SPI_4LINE_RGB888,
	SPI_4SDA_RGB565,
	SPI_4SDA_RGB666,
	SPI_4SDA_RGB888
};

/**
 * struct artinchip_dbi_spi_config - ArtInChip DBI SPI interface configuration
 * @qspi_mode: Quad SPI mode enable flag
 * @vbp_num: Vertical back porch number configuration
 * @code1_cfg: Code1 configuration setting
 * @code: Array of 3 SPI command codes for QSPI operation
 *
 */
struct artinchip_dbi_spi_config {
	unsigned int qspi_mode;
	unsigned int vbp_num;
	unsigned int code1_cfg;
	unsigned int code[3];
};

/**
 * struct artinchip_dbi_panel_config - ArtInChip DBI panel configuration
 * @dbi_mode: DBI interface mode selection (I8080 or SPI)
 * @dbi_format: DBI interface format specification
 * @first_line: First line command configuration
 * @other_line: Other lines command configuration
 * @spi: Pointer to SPI-specific configuration (valid only when dbi_mode is SPI)
 */
struct artinchip_dbi_panel_config {
	unsigned int dbi_mode;
	unsigned int dbi_format;
	unsigned int first_line;
	unsigned int other_line;
	struct artinchip_dbi_spi_config *spi;
};

/**
 * struct mipi_dbi_msg - write dbi buffer
 * @len: length of buf
 * @buf: data to be written
 */
struct mipi_dbi_msg {
	const u8 *buf;
	size_t len;
};

/**
 * struct mipi_dbi_host_ops - dbi bus operations
 * @attach: attach dbi device to dbi host
 * @detach: detach dbi device from dbi host
 * @transfer: transmit a dbi packet
 *
 * dbi packets transmitted by .transfer() are passed in as mipi_dbi_msg
 * structures. This structure contains information about the type of packet
 * being transmitted as well as the transmit and receive buffers. When an
 * error is encountered during transmission, this function will return a
 * negative error code. On success it shall return the number of bytes
 * transmitted for write packets or the number of bytes received for read
 * packets.
 *
 * Note that typically dbi packet transmission is atomic, so the .transfer()
 * function will seldomly return anything other than the number of bytes
 * contained in the transmit buffer on success.
 *
 * Also note that those callbacks can be called no matter the state the
 * host is in. Drivers that need the underlying device to be powered to
 * perform these operations will first need to make sure it's been
 * properly enabled.
 */
struct mipi_dbi_host_ops {
	int (*attach)(struct mipi_dbi_host *host,
		      struct mipi_dbi_device *dbi);
	int (*detach)(struct mipi_dbi_host *host,
		      struct mipi_dbi_device *dbi);
	ssize_t (*transfer)(struct mipi_dbi_host *host,
			    const struct mipi_dbi_msg *msg);
};

/**
 * struct mipi_dbi_host - dbi host device
 * @dev: driver model device node for this dbi host
 * @ops: dbi host operations
 * @list: list management
 */
struct mipi_dbi_host {
	struct device *dev;
	const struct mipi_dbi_host_ops *ops;
	struct list_head list;
};

int mipi_dbi_host_register(struct mipi_dbi_host *host);
void mipi_dbi_host_unregister(struct mipi_dbi_host *host);
struct mipi_dbi_host *of_find_mipi_dbi_host_by_node(struct device_node *node);

enum mipi_dbi_pixel_format {
	MIPI_DBI_FMT_RGB888,
	MIPI_DBI_FMT_RGB666,
	MIPI_DBI_FMT_RGB666_PACKED,
	MIPI_DBI_FMT_RGB565,
};

#define DBI_DEV_NAME_SIZE		20

/**
 * struct mipi_dbi_device_info - template for creating a mipi_dbi_device
 * @type: dbi peripheral chip type
 * @node: pointer to OF device node or NULL
 *
 * This is populated and passed to mipi_dbi_device_new to create a new
 * dbi device
 */
struct mipi_dbi_device_info {
	char type[DBI_DEV_NAME_SIZE];
	struct device_node *node;
};

/**
 * struct mipi_dbi_device - dbi peripheral device
 * @host: dbi host for this peripheral
 * @dev: driver model device node for this peripheral
 * @attached: the dbi device has been successfully attached
 * @name: dbi peripheral chip type
 * @format: pixel format for video mode
 * @dsc: panel/bridge DSC pps payload to be sent
 */
struct mipi_dbi_device {
	struct mipi_dbi_host *host;
	struct device dev;
	bool attached;

	char name[DBI_DEV_NAME_SIZE];
	enum mipi_dbi_pixel_format format;
	struct drm_dsc_config *dsc;
};

#define MIPI_DBI_MODULE_PREFIX "mipi-dbi:"

#define to_mipi_dbi_device(__dev)	container_of_const(__dev, struct mipi_dbi_device, dev)

/**
 * mipi_dbi_pixel_format_to_bpp - obtain the number of bits per pixel for any
 *                                given pixel format defined by the MIPI dbi
 *                                specification
 * @fmt: MIPI dbi pixel format
 *
 * Returns: The number of bits per pixel of the given pixel format.
 */
static inline int mipi_dbi_pixel_format_to_bpp(enum mipi_dbi_pixel_format fmt)
{
	switch (fmt) {
	case MIPI_DBI_FMT_RGB888:
	case MIPI_DBI_FMT_RGB666:
		return 24;

	case MIPI_DBI_FMT_RGB666_PACKED:
		return 18;

	case MIPI_DBI_FMT_RGB565:
		return 16;
	}

	return -EINVAL;
}

struct mipi_dbi_device *
mipi_dbi_device_register_full(struct mipi_dbi_host *host,
			      const struct mipi_dbi_device_info *info);
void mipi_dbi_device_unregister(struct mipi_dbi_device *dbi);
struct mipi_dbi_device *
devm_mipi_dbi_device_register_full(struct device *dev, struct mipi_dbi_host *host,
				   const struct mipi_dbi_device_info *info);
struct mipi_dbi_device *of_find_mipi_dbi_device_by_node(struct device_node *np);
int mipi_dbi_attach(struct mipi_dbi_device *dbi);
int mipi_dbi_detach(struct mipi_dbi_device *dbi);
int devm_mipi_dbi_attach(struct device *dev, struct mipi_dbi_device *dbi);

ssize_t mipi_dbi_write_buffer(struct mipi_dbi_device *dbi,
				  const void *data, size_t len);

/**
 * mipi_dbi_dcs_write_seq - transmit a DCS command with payload
 * @dbi: dbi peripheral device
 * @cmd: Command
 * @seq: buffer containing data to be transmitted
 */
#define mipi_dbi_write_seq(dbi, cmd, seq...)                           \
	do {                                                               \
		static const u8 d[] = { cmd, seq };                        \
		struct device *dev = &dbi->dev;                            \
		int ret;                                                   \
		ret = mipi_dbi_write_buffer(dbi, d, ARRAY_SIZE(d));    \
		if (ret < 0) {                                             \
			dev_err_ratelimited(                               \
				dev, "sending command %#02x failed: %d\n", \
				cmd, ret);                                 \
			return ret;                                        \
		}                                                          \
	} while (0)

/**
 * struct mipi_dbi_driver - dbi driver
 * @driver: device driver model driver
 * @probe: callback for device binding
 * @remove: callback for device unbinding
 * @shutdown: called at shutdown time to quiesce the device
 */
struct mipi_dbi_driver {
	struct device_driver driver;
	int(*probe)(struct mipi_dbi_device *dbi);
	void (*remove)(struct mipi_dbi_device *dbi);
	void (*shutdown)(struct mipi_dbi_device *dbi);
};

static inline struct mipi_dbi_driver *
to_mipi_dbi_driver(struct device_driver *driver)
{
	return container_of(driver, struct mipi_dbi_driver, driver);
}

static inline void *mipi_dbi_get_drvdata(const struct mipi_dbi_device *dbi)
{
	return dev_get_drvdata(&dbi->dev);
}

static inline void mipi_dbi_set_drvdata(struct mipi_dbi_device *dbi, void *data)
{
	dev_set_drvdata(&dbi->dev, data);
}

int mipi_dbi_driver_register_full(struct mipi_dbi_driver *driver,
				  struct module *owner);
void mipi_dbi_driver_unregister(struct mipi_dbi_driver *driver);

#define mipi_dbi_driver_register(driver) \
	mipi_dbi_driver_register_full(driver, THIS_MODULE)

#define module_mipi_dbi_driver(__mipi_dbi_driver) \
	module_driver(__mipi_dbi_driver, mipi_dbi_driver_register, \
			mipi_dbi_driver_unregister)

#endif /* __ARTINCHIP_MIPI_DBI_HOST_H__ */
