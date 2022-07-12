/*
 * (C) Copyright 2019 Rockchip Electronics Co., Ltd
 *
 * SPDX-License-Identifier:     GPL-2.0+
 */

#include <common.h>
#include <command.h>
#include <console.h>
#include <power/pmic.h>
#include <dm.h>

static int do_download(cmd_tbl_t *cmdtp, int flag,
		       int argc, char * const argv[])
{
	struct udevice *pmic;
	int ret;

	disable_ctrlc(1);
#ifdef CONFIG_CMD_ROCKUSB
	run_command("rockusb 0 $devtype $devnum", 0);
#endif
	printf("Enter rockusb failed, fallback to bootrom...\n");
	flushc();
	//run_command("rbrom", 0);
	ret = uclass_get_device(UCLASS_PMIC, 0, &pmic);
	if (ret )
		printf("error: get pmic device failed\n");
	pmic_shutdown(pmic);
	printf("shutdown: pmic_shutdown\n");

	return 0;
}

U_BOOT_CMD_ALWAYS(
	download, 1, 1, do_download,
	"enter rockusb/bootrom download mode", ""
);
