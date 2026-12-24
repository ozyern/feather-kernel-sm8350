// SPDX-License-Identifier: GPL-2.0-only
/* The stock SM8350 OPLUS ODM images reference these procfs links. */
#include <linux/ctype.h>
#include <linux/init.h>
#include <linux/of.h>
#include <linux/printk.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/string.h>

static int __init martini_sim_mode(void)
{
	static const char key[] = "simcardnum.doublesim=";
	struct device_node *chosen;
	const char *args, *word;
	int ret, mode = -EINVAL;

	chosen = of_find_node_by_path("/chosen");
	if (!chosen)
		return -ENOENT;
	ret = of_property_read_string(chosen, "bootargs", &args);
	if (ret)
		goto out;
	for (word = args; (word = strstr(word, key)); word += sizeof(key) - 1) {
		char value = word[sizeof(key) - 1];

		if (word != args && !isspace(word[-1]))
			continue;
		if (mode >= 0 || (value != '0' && value != '1') ||
		    (word[sizeof(key)] && !isspace(word[sizeof(key)]))) {
			mode = -EINVAL;
			break;
		}
		mode = value - '0';
	}
	ret = mode;
out:
	of_node_put(chosen);
	return ret;
}

static int oplus_project_show(struct seq_file *m, void *v)
{
	seq_puts(m, m->private);
	return 0;
}

static char oplus_project_values[6][16] = {
	/* Zero on retail units: no engineering build, not confidential. */
	[4] = "0",
	[5] = "0",
};

/* Board data of the bootloader, the ROM's project service reads it here. */
static void __init oplus_project_entries(struct proc_dir_entry *dir)
{
	static const struct {
		const char *name;
		const char *key;
		const char *prefix;
	} entries[] = {
		{ "prjName", "androidboot.prjname=", "" },
		{ "pcbVersion", "androidboot.hw_version=", "" },
		{ "RFType", "androidboot.rf_version=", "" },
		{ "serialID", "androidboot.serialno=", "0x" },
		{ "engVersion" },
		{ "isConfidential" },
	};
	const char *args, *arg;
	int i;

	if (of_property_read_string(of_chosen, "bootargs", &args))
		return;

	for (i = 0; i < ARRAY_SIZE(entries); i++) {
		if (entries[i].key) {
			arg = strstr(args, entries[i].key);
			if (!arg)
				continue;
			arg += strlen(entries[i].key);
			snprintf(oplus_project_values[i], sizeof(oplus_project_values[i]),
				 "%s%.*s", entries[i].prefix, (int)strcspn(arg, " "), arg);
		}
		proc_create_single_data(entries[i].name, 0444, dir, oplus_project_show,
					oplus_project_values[i]);
	}
}

static int __init martini_oplus_manifest_init(void)
{
	static const char * const manifest[] = {
		"/vendor/odm/etc/vintf/manifest_ssss.xml",
		"/vendor/odm/etc/vintf/manifest_dsds.xml",
	};
	static const char * const telephony[] = {
		"/vendor/odm/etc/vintf/telephony_manifest_ssss.xml",
		"/vendor/odm/etc/vintf/telephony_manifest_dsds.xml",
	};
	struct proc_dir_entry *version, *network;
	int mode;

	if (!of_machine_is_compatible("oplus,sm8350"))
		return 0;

	mode = martini_sim_mode();
	if (mode < 0) {
		pr_warn("MARTINI618: stock SIM configuration unavailable (%d)\n", mode);
		return mode;
	}

	version = proc_mkdir("oplusVersion", NULL);
	if (!version)
		return -ENOMEM;
	if (!proc_symlink("manifest", version, manifest[mode]) ||
	    !proc_symlink("telephony_manifest", version, telephony[mode]))
		goto remove_version;

	/* The ROM's network_manifest_{ssss,dsds}.xml links to the same
	 * corresponding telephony manifest in the ODM image. */
	network = proc_mkdir("oplusManifest", NULL);
	if (!network)
		goto remove_version;
	if (!proc_symlink("network_manifest", network, telephony[mode])) {
		proc_remove(network);
		goto remove_version;
	}
	oplus_project_entries(version);
	pr_notice("MARTINI618: stock ODM manifest links ready (%s)\n", mode ? "dsds" : "ssss");
	return 0;

remove_version:
	proc_remove(version);
	return -ENOMEM;
}
arch_initcall(martini_oplus_manifest_init);
