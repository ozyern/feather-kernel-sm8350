/* SPDX-License-Identifier: GPL-2.0-only */
#include <linux/firmware.h>
#include <linux/of_address.h>
#include <linux/soc/qcom/mdt_loader.h>
#include "vidc_power_618.h"

/* The repackaged file if there is one, otherwise the one in the stock ROM. */
static int vidc_request_firmware(struct device *dev, const struct firmware **fw,
				 char *name, size_t len)
{
	const char *prop;

	if (!of_property_read_string(dev->of_node, "firmware-name", &prop)) {
		strscpy(name, prop, len);
		if (!firmware_request_nowarn(fw, name, dev))
			return 0;
	}
	if (of_property_read_string(dev->of_node, "vidc,firmware-name", &prop))
		return -ENOENT;
	snprintf(name, len, "%s.mbn", prop);
	return request_firmware(fw, name, dev);
}

static void *vidc_load_firmware(struct platform_device *pdev)
{
	char name[64];
	const struct firmware *fw;
	struct qcom_scm_pas_metadata metadata = {};
	struct device_node *node;
	struct resource region;
	void *mapping;
	ssize_t size;
	int ret;

	node = of_parse_phandle(pdev->dev.of_node, "memory-region", 0);
	if (!node)
		return ERR_PTR(-EINVAL);
	ret = of_address_to_resource(node, 0, &region);
	of_node_put(node);
	if (ret)
		return ERR_PTR(ret);
	ret = vidc_request_firmware(&pdev->dev, &fw, name, sizeof(name));
	if (ret)
		return ERR_PTR(ret);
	size = qcom_mdt_get_size(fw);
	if (size < 0 || size > resource_size(&region)) {
		ret = -EINVAL;
		goto release;
	}
	mapping = memremap(region.start, resource_size(&region), MEMREMAP_WC);
	if (!mapping) {
		ret = -ENOMEM;
		goto release;
	}
	ret = qcom_mdt_pas_init(&pdev->dev, fw, name, 9,
				region.start, &metadata);
	if (!ret)
		ret = qcom_mdt_load_no_init(&pdev->dev, fw,
			name, mapping,
			region.start, resource_size(&region), NULL);
	memunmap(mapping);
	if (!ret)
		ret = qcom_scm_pas_auth_and_reset(9);
	qcom_scm_pas_metadata_release(&metadata);
	pr_info("VIDC_FW: load/auth rc=%d\n", ret);
release:
	release_firmware(fw);
	return ret ? ERR_PTR(ret) : (void *)9UL;
}

static void vidc_unload_firmware(void *cookie)
{
	int ret = qcom_scm_pas_shutdown((unsigned long)cookie);

	pr_info("VIDC_FW: shutdown rc=%d\n", ret);
}
