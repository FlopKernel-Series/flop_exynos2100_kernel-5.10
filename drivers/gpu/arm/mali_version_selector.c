// SPDX-License-Identifier: GPL-2.0
/*
 * Mali KMD version selector
 *
 * Parses mali.version= cmdline param into the version string
 * defined in init/main.c for Mali KMD modules to check.
 */

#include <linux/init.h>

extern void __init mali_set_selected_version(const char *ver);

static int __init mali_version_setup(char *str)
{
	mali_set_selected_version(str);
	return 1;
}
__setup("mali.version=", mali_version_setup);
