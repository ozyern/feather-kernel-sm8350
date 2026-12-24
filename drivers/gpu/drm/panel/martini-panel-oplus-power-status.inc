/* Small compatibility ABI expected by the ColorOS display HAL. */
#include <linux/uidgid.h>

#define MARTINI_OPLUS_POWER_OFF		0
#define MARTINI_OPLUS_POWER_DOZE	1
#define MARTINI_OPLUS_POWER_ON		2
#define MARTINI_OPLUS_POWER_DOZE_SUSPEND	3
#define MARTINI_OPLUS_POWER_ON_UNKNOWN	4

static DEFINE_MUTEX(martini_oplus_power_status_lock);
static struct kobject *martini_oplus_display_kobj;
static int martini_oplus_kernel_power_status = MARTINI_OPLUS_POWER_OFF;
static int martini_oplus_request_power_status;

static ssize_t martini_oplus_power_status_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	int kernel_status, request_status;

	mutex_lock(&martini_oplus_power_status_lock);
	kernel_status = martini_oplus_kernel_power_status;
	request_status = martini_oplus_request_power_status;
	mutex_unlock(&martini_oplus_power_status_lock);

	return sysfs_emit(buf, "kernel power :%d   request power :%d\n",
			  kernel_status, request_status);
}

static ssize_t martini_oplus_power_status_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	int status, ret;

	ret = kstrtoint(buf, 10, &status);
	if (ret)
		return ret;
	if (status < 0 || status > 6)
		return -EINVAL;

	mutex_lock(&martini_oplus_power_status_lock);
	martini_oplus_request_power_status = status;
	mutex_unlock(&martini_oplus_power_status_lock);
	pr_debug("martini_oplus_power_status request=%d\n", status);

	return count;
}

static struct kobj_attribute martini_oplus_power_status_attr =
	__ATTR(power_status, 0644, martini_oplus_power_status_show,
	       martini_oplus_power_status_store);

static int martini_oplus_power_status_init(void)
{
	struct kobject *kobj;
	int ret;

	if (martini_oplus_display_kobj)
		return 0;

	kobj = kobject_create_and_add("oplus_display", kernel_kobj);
	if (!kobj)
		return -ENOMEM;

	ret = sysfs_create_file(kobj, &martini_oplus_power_status_attr.attr);
	if (ret) {
		kobject_put(kobj);
		return ret;
	}

	/* ColorOS runs the hardware composer as Android system:graphics. */
	ret = sysfs_file_change_owner(kobj, martini_oplus_power_status_attr.attr.name,
				      KUIDT_INIT(1000), KGIDT_INIT(1003));
	if (ret) {
		sysfs_remove_file(kobj, &martini_oplus_power_status_attr.attr);
		kobject_put(kobj);
		return ret;
	}

	martini_oplus_display_kobj = kobj;
	pr_debug("martini_oplus_power_status_init ready=1 uid=1000 gid=1003\n");
	return 0;
}

#ifndef MODULE
static int __init martini_oplus_power_status_early_init(void)
{
	int ret = martini_oplus_power_status_init();

	if (ret)
		pr_err("martini_oplus_power_status_init failed: %d\n", ret);
	return ret;
}
subsys_initcall(martini_oplus_power_status_early_init);
#else
static void martini_oplus_power_status_exit(void)
{
	struct kobject *kobj = martini_oplus_display_kobj;

	martini_oplus_display_kobj = NULL;
	if (kobj) {
		sysfs_remove_file(kobj, &martini_oplus_power_status_attr.attr);
		kobject_put(kobj);
	}

	mutex_lock(&martini_oplus_power_status_lock);
	martini_oplus_kernel_power_status = MARTINI_OPLUS_POWER_OFF;
	martini_oplus_request_power_status = 0;
	mutex_unlock(&martini_oplus_power_status_lock);
}
#endif

static void martini_oplus_power_status_set(int status)
{
	mutex_lock(&martini_oplus_power_status_lock);
	if (martini_oplus_kernel_power_status != status) {
		martini_oplus_kernel_power_status = status;
		pr_debug("martini_oplus_power_status kernel=%d request=%d\n",
			     status, martini_oplus_request_power_status);
	}
	mutex_unlock(&martini_oplus_power_status_lock);
}
