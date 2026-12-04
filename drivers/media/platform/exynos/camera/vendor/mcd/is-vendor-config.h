/*
* Samsung Exynos5 SoC series FIMC-IS driver
 *
 * exynos5 fimc-is vender functions
 *
 * Copyright (c) 2015 Samsung Electronics Co., Ltd
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#ifndef IS_VENDOR_CONFIG_H
#define IS_VENDOR_CONFIG_H

#define USE_BINARY_PADDING_DATA_ADDED	/* for DDK signature */

#if defined(USE_BINARY_PADDING_DATA_ADDED) && (defined(CONFIG_USE_SIGNED_BINARY) || defined(CONFIG_SAMSUNG_PRODUCT_SHIP))
#define USE_TZ_CONTROLLED_MEM_ATTRIBUTE
#endif

#define USE_CAMERA_ACTUATOR_12BIT_POSITION

#if IS_ENABLED(CONFIG_DMABUF_SAMSUNG_HEAPS)
#define USE_CAMERA_HEAP
#define USE_CAMERA_HEAP_FOR_ALL
#ifdef USE_CAMERA_HEAP
#define CAMERA_HEAP_NAME		"camera"
#define CAMERA_HEAP_NAME_LEN		6
#define CAMERA_HEAP_UNCACHED_NAME	"camera-uncached"
#define CAMERA_HEAP_UNCACHED_NAME_LEN	15
#endif
#endif

#include <linux/sec_detect.h>

#if defined(CONFIG_CAMERA_UNIFIED_V01)
#include "is-vendor-config_unified_v01.h"
#elif defined(CONFIG_CAMERA_USU_V01)
#include "is-vendor-config_usu_v01.h"
#elif defined(CONFIG_CAMERA_USU_V02)
#include "is-vendor-config_usu_v02.h"
#elif defined(CONFIG_CAMERA_USU_V03)
#include "is-vendor-config_usu_v03.h"
#elif defined(CONFIG_CAMERA_RSU_V09)
#include "is-vendor-config_rsu_v09.h"
#else
#include "is-vendor-config_usu_v02.h" /* Default */
#endif

#endif
