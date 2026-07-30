/*
 * Secure RPMB Driver for Exynos scsi rpmb
 *
 * Copyright (C) 2016 Samsung Electronics Co., Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "ufshcd.h"
#include "ufs-cal-if.h"
#include "ufs-exynos.h"
#include <scsi/scsi_device.h>

#define RV_SUCCESS	0

struct ufs_hba *hba_srpmb;

/* Taken from ufshcd.c */
static inline u16 ufshcd_upiu_wlun_to_scsi_wlun(u8 upiu_wlun_id)
{
	return (upiu_wlun_id & ~UFS_UPIU_WLUN_ID) | SCSI_W_LUN_BASE;
}

int exynos_ufs_srpmb_config(struct ufs_hba *hba)
{
	if (hba) {
		hba_srpmb = hba;
		return RV_SUCCESS;
	}

	return -1;
}

struct scsi_device *exynos_ufs_srpmb_sdev(void)
{
	struct scsi_device *sdev_rpmb;

	if (!hba_srpmb)
		return NULL;

	if (!hba_srpmb->sdev_ufs_device)
		return NULL;

	/*
	 * Keep the lookup reference to replace hba->sdev_rpmb
	 * see: 968af1dd93db.
	 */
	sdev_rpmb = scsi_device_lookup(hba_srpmb->host, 0, 0,
			ufshcd_upiu_wlun_to_scsi_wlun(UFS_UPIU_RPMB_WLUN));

	return sdev_rpmb;
}
EXPORT_SYMBOL(exynos_ufs_srpmb_sdev);
