/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_THROTTLERS_PROTECTION_H
#define _LINUX_THROTTLERS_PROTECTION_H

#include <linux/types.h>

enum throttlers_mode {
	THROTTLERS_OFF,
	THROTTLERS_MAX,
	THROTTLERS_MIN_MAX,
};

#ifdef CONFIG_SYSFS
enum throttlers_mode throttlers_protection_mode(void);
bool throttlers_current(void);
#else
static inline enum throttlers_mode throttlers_protection_mode(void)
{
	return THROTTLERS_OFF;
}

static inline bool throttlers_current(void)
{
	return false;
}
#endif

static inline bool throttlers_block_max(void)
{
	return throttlers_protection_mode() >= THROTTLERS_MAX &&
	       throttlers_current();
}

static inline bool throttlers_block_min(void)
{
	return throttlers_protection_mode() >= THROTTLERS_MIN_MAX &&
	       throttlers_current();
}
#endif
