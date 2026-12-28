/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __HIPHI_BOOT_H
#define __HIPHI_BOOT_H

#include <linux/init.h>
#include <linux/types.h>

#ifdef CONFIG_HIPHI_BUILTIN_DTB
void __init hiphi_replace_fdt(phys_addr_t dt_phys);
#else
static inline void hiphi_replace_fdt(phys_addr_t dt_phys) { }
#endif

#endif
