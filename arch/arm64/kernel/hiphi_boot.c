// SPDX-License-Identifier: GPL-2.0-only
/*
 * Motorola Edge 30 Pro (hiphi): replace the bootloader's vendor device tree
 * with the mainline one linked into the kernel.
 *
 * ABL merges the vendor_boot DTB with Motorola's dtbo overlays and only
 * accepts trees of that shape, so vendor_boot and dtbo stay stock. RAM banks,
 * firmware carve-outs and the initrd location are still taken from ABL, since
 * they differ between RAM sizes and firmware releases.
 *
 * The builtin-DTB idea comes from the Xiaomi 13 (fuxi) and Xiaomi 12 (cupid)
 * mainline ports.
 */
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kobject.h>
#include <linux/libfdt.h>
#include <linux/memblock.h>
#include <linux/of_fdt.h>
#include <linux/of.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <asm/setup.h>
#include <asm/sections.h>

#include "hiphi_boot.h"

extern const u8 hiphi_dtb[], hiphi_dtb_end[];

static phys_addr_t abl_fdt_pa;
static size_t abl_fdt_size;

/* Keep every region the vendor tree sets aside, whatever our own DTS says. */
static void __init hiphi_import_reserved(const void *fdt)
{
	int parent, node, n = 0;

	parent = fdt_path_offset(fdt, "/reserved-memory");
	if (parent < 0) {
		pr_warn("hiphi: no /reserved-memory from ABL\n");
		return;
	}

	fdt_for_each_subnode(node, fdt, parent) {
		const char *name = fdt_get_name(fdt, node, NULL);
		const __be32 *reg;
		const char *status;
		int len;

		status = fdt_getprop(fdt, node, "status", NULL);
		if (status && strcmp(status, "okay") && strcmp(status, "ok"))
			continue;

		/* /reserved-memory uses two address and two size cells */
		reg = fdt_getprop(fdt, node, "reg", &len);
		for (; reg && len >= 16; reg += 4, len -= 16) {
			phys_addr_t base = of_read_number(reg, 2);
			phys_addr_t size = of_read_number(reg + 2, 2);

			if (!size)
				continue;
			/*
			 * Never map any of it, "no-map" or not: reserving a
			 * range here would make our own no-map node for the
			 * same range fail.
			 */
			memblock_mark_nomap(base, size);
			pr_info("hiphi: ABL reserves %pa+%pa %s\n",
				&base, &size, name ?: "?");
			n++;
		}
	}
	pr_info("hiphi: imported %d reserved regions\n", n);
}

/*
 * ABL's command line is full of Android options, so ignore it apart from
 * "pmos*" arguments and anything explicitly prefixed with "hiphi:".
 */
static void __init hiphi_import_cmdline(const char *p, int len)
{
	const char *end = p + strnlen(p, len);

	while (p < end) {
		const char *tok;
		size_t n;

		while (p < end && *p == ' ')
			p++;
		tok = p;
		while (p < end && *p != ' ')
			p++;
		n = p - tok;

		if (n > 6 && !strncmp(tok, "hiphi:", 6)) {
			tok += 6;
			n -= 6;
		} else if (n < 4 || strncmp(tok, "pmos", 4)) {
			continue;
		}
		if (strlen(boot_command_line) + n + 2 > COMMAND_LINE_SIZE) {
			pr_warn("hiphi: command line full\n");
			return;
		}
		strlcat(boot_command_line, " ", COMMAND_LINE_SIZE);
		strncat(boot_command_line, tok, n);
	}
}

void __init hiphi_replace_fdt(phys_addr_t dt_phys)
{
	const void *abl = initial_boot_params;
	const char *args, *panel;
	int chosen, len = 0;

	/* Anything that isn't a waipio phone (QEMU, say) boots normally. */
	if (!abl || fdt_node_check_compatible(abl, 0, "qcom,waipio"))
		return;

	abl_fdt_pa = dt_phys;
	abl_fdt_size = fdt_totalsize(abl);

	hiphi_import_reserved(abl);

	chosen = fdt_path_offset(abl, "/chosen");
	args = chosen < 0 ? NULL : fdt_getprop(abl, chosen, "bootargs", &len);
	panel = chosen < 0 ? NULL :
		fdt_getprop(abl, chosen, "mmi,panel_name", NULL);
	pr_info("hiphi: panel %s\n", panel ?: "unknown");

	/* bootargs from our /chosen replace the vendor ones here */
	if (!early_init_dt_verify((void *)hiphi_dtb, __pa_symbol(hiphi_dtb))) {
		pr_crit("hiphi: builtin DTB is invalid\n");
		return;
	}
	early_init_dt_scan_chosen(boot_command_line);
	if (args)
		hiphi_import_cmdline(args, len);
}

/* Expose the vendor tree: it names the panel and the exact board revision. */
static struct bin_attribute abl_fdt_attr = {
	.attr = { .name = "abl_fdt", .mode = 0400 },
	.read = sysfs_bin_attr_simple_read,
};

static int __init hiphi_abl_fdt_init(void)
{
	if (!abl_fdt_pa)
		return 0;

	abl_fdt_attr.private = memremap(abl_fdt_pa, abl_fdt_size, MEMREMAP_WB);
	if (!abl_fdt_attr.private)
		return -ENOMEM;
	abl_fdt_attr.size = abl_fdt_size;
	return sysfs_create_bin_file(firmware_kobj, &abl_fdt_attr);
}
late_initcall(hiphi_abl_fdt_init);
