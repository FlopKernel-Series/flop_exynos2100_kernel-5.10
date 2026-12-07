// SPDX-License-Identifier: GPL-2.0
/*
 * Stub symbols for legacy Clang CFI and GKI LKMs.
 */

#ifndef CONFIG_DEBUG_LIST
#define __list_add_valid __list_add_valid_inline
#define __list_del_entry_valid __list_del_entry_valid_inline
#endif

#include <linux/export.h>
#include <linux/jump_label.h>
#include <linux/list.h>
#include <linux/types.h>

#ifndef CONFIG_DEBUG_LIST
#undef __list_add_valid
#undef __list_del_entry_valid

bool __list_add_valid(struct list_head *new, struct list_head *prev,
		      struct list_head *next)
{
	return true;
}
EXPORT_SYMBOL(__list_add_valid);

bool __list_del_entry_valid(struct list_head *entry)
{
	return true;
}
EXPORT_SYMBOL(__list_del_entry_valid);
#endif

void __cfi_slowpath(u64 id, void *ptr)
{
}
EXPORT_SYMBOL(__cfi_slowpath);

void __cfi_slowpath_diag(u64 id, void *ptr, void *diag)
{
}
EXPORT_SYMBOL(__cfi_slowpath_diag);

void __cfi_check(u64 id, void *ptr, void *diag)
{
}
EXPORT_SYMBOL(__cfi_check);

void __ubsan_handle_cfi_check_fail(void *data, void *ptr, void *vtable)
{
}
EXPORT_SYMBOL(__ubsan_handle_cfi_check_fail);

void __ubsan_handle_cfi_check_fail_abort(void *data, void *ptr, void *vtable)
{
}
EXPORT_SYMBOL(__ubsan_handle_cfi_check_fail_abort);

#ifndef CONFIG_KASAN_HW_TAGS
DEFINE_STATIC_KEY_FALSE(kasan_flag_enabled);
EXPORT_SYMBOL(kasan_flag_enabled);
#endif

#if defined(CONFIG_STACKPROTECTOR) && defined(CONFIG_STACKPROTECTOR_PER_TASK)
unsigned long __stack_chk_guard __ro_after_init = 0x000a0dff000a0dffUL;
EXPORT_SYMBOL(__stack_chk_guard);
#endif
