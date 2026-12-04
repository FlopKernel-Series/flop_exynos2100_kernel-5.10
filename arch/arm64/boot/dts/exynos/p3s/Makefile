# SPDX-License-Identifier: GPL-2.0
dtbo-y += p3s_eur_openx_w01_r02.dtbo
dtbo-y += p3s_eur_openx_w01_r16.dtbo
dtbo-y += p3s_eur_openx_w01_r17.dtbo
dtbo-y += p3s_eur_openx_w01_r18.dtbo
dtbo-y += p3s_eur_openx_w01_r19.dtbo
dtbo-y += p3s_eur_openx_w01_r20.dtbo
dtbo-y += p3s_eur_openx_w01_r21.dtbo
dtbo-y += p3s_eur_openx_w01_r22.dtbo

targets += dtbs

DTB_LIST  := $(dtb-y) $(dtbo-y)
always    := $(DTB_LIST)

dtbs: $(addprefix $(obj)/, $(DTB_LIST))

clean-files := *.dtb*
