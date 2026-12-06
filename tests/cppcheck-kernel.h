/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Stand-ins for kernel macros that appear in #if lines, for cppcheck
 * (tests/check-static.sh). cppcheck does not read the kernel headers.
 */
#define IS_ENABLED(option) 0
#define IS_BUILTIN(option) 0
#define IS_MODULE(option) 0
#define LINUX_VERSION_CODE 0
#define KERNEL_VERSION(a, b, c) 0
#define __stringify(x) #x
#define MODULE_PARM_DESC(name, desc)
#define MODULE_LICENSE(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_VERSION(x)
#define MODULE_DEVICE_TABLE(type, name)
#define MODULE_FIRMWARE(x)
#define module_param_named(name, value, type, perm)
#define module_param_cb(name, ops, arg, perm)
#define module_param(name, type, perm)
#define module_usb_driver(drv)
#define module_init(fn)
#define module_exit(fn)
