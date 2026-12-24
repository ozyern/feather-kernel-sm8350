// SPDX-License-Identifier: GPL-2.0-only
/* ColorOS remote-storage shared memory, matching the stock SM8350 UIO ABI. */
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/uio_driver.h>

struct martini_rmtfs_uio {
	struct uio_info info;
	struct device *dev;
	phys_addr_t addr;
	size_t size;
	u64 owners;
};

static int martini_rmtfs_uio_mmap(struct uio_info *info, struct vm_area_struct *vma)
{
	struct martini_rmtfs_uio *mem = info->priv;
	int ret;

	if (vma->vm_pgoff || vma->vm_end - vma->vm_start > mem->size)
		return -EINVAL;
	vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
	ret = remap_pfn_range(vma, vma->vm_start, mem->addr >> PAGE_SHIFT,
			      vma->vm_end - vma->vm_start, vma->vm_page_prot);
	dev_info(mem->dev, "Martini rmtfs mmap: size=%lx ret=%d\n",
		 vma->vm_end - vma->vm_start, ret);
	return ret;
}

static void martini_rmtfs_uio_release(void *data)
{
	struct martini_rmtfs_uio *mem = data;
	struct qcom_scm_vmperm host = {
		.vmid = QCOM_SCM_VMID_HLOS,
		.perm = QCOM_SCM_PERM_RW,
	};
	int ret;

	ret = qcom_scm_assign_mem(mem->addr, mem->size, &mem->owners, &host, 1);
	if (ret) {
		/* Reserved memory remains unavailable to the normal allocator. */
		dev_err(mem->dev, "cannot reclaim remote storage memory: %d\n", ret);
		return;
	}
}

static int martini_rmtfs_uio_probe(struct platform_device *pdev)
{
	struct qcom_scm_vmperm perms[] = {
		{ QCOM_SCM_VMID_HLOS, QCOM_SCM_PERM_RW },
		{ QCOM_SCM_VMID_MSS_MSA, QCOM_SCM_PERM_RW },
	};
	struct device *dev = &pdev->dev;
	struct martini_rmtfs_uio *mem;
	struct device_node *region;
	struct reserved_mem *rmem;
	const char *name;
	u32 client;
	int ret;

	if (!of_machine_is_compatible("oplus,sm8350"))
		return -ENODEV;
	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;
	ret = of_property_read_u32(dev->of_node, "qcom,client-id", &client);
	if (ret)
		return ret;
	if (client != 1)
		return -EINVAL;
	region = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!region)
		return -EINVAL;
	rmem = of_reserved_mem_lookup(region);
	of_node_put(region);
	/* Only expose the board's dedicated remote-filesystem carveout. */
	if (!rmem || rmem->base != 0x9b800000 || rmem->size != 0x280000)
		return -EINVAL;
	ret = of_property_read_string(dev->of_node, "reg-names", &name);
	if (ret)
		return ret;
	mem = devm_kzalloc(dev, sizeof(*mem), GFP_KERNEL);
	if (!mem)
		return -ENOMEM;
	mem->dev = dev;
	mem->addr = rmem->base;
	mem->size = rmem->size;
	mem->owners = BIT(QCOM_SCM_VMID_HLOS);
	ret = qcom_scm_assign_mem(mem->addr, mem->size, &mem->owners, perms, ARRAY_SIZE(perms));
	if (ret) {
		return dev_err_probe(dev, ret, "remote storage memory assignment failed\n");
	}
	ret = devm_add_action_or_reset(dev, martini_rmtfs_uio_release, mem);
	if (ret)
		return ret;
	mem->info.name = name;
	mem->info.version = "1.0";
	mem->info.irq = UIO_IRQ_NONE;
	mem->info.priv = mem;
	mem->info.mmap = martini_rmtfs_uio_mmap;
	mem->info.mem[0].name = name;
	mem->info.mem[0].addr = mem->addr;
	mem->info.mem[0].size = mem->size;
	mem->info.mem[0].memtype = UIO_MEM_PHYS;
	ret = devm_uio_register_device(dev, &mem->info);
	if (ret)
		return ret;
	dev_info(dev, "Martini remote storage: %s client=%u reserved=%pa size=%zx\n",
		 name, client, &mem->addr, mem->size);
	return 0;
}

static const struct of_device_id martini_rmtfs_uio_match[] = {
	{ .compatible = "oneplus,martini-rmtfs-uio" },
	{},
};
MODULE_DEVICE_TABLE(of, martini_rmtfs_uio_match);

static struct platform_driver martini_rmtfs_uio_driver = {
	.probe = martini_rmtfs_uio_probe,
	.driver = {
		.name = "martini-rmtfs-uio",
		.of_match_table = martini_rmtfs_uio_match,
	},
};
module_platform_driver(martini_rmtfs_uio_driver);
MODULE_LICENSE("GPL");
