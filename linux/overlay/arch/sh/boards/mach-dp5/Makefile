# SPDX-License-Identifier: GPL-2.0-only
obj-y	:= setup.o lcd.o console.o keys.o

ifeq ($(CONFIG_SH_DP5_EXQLEM),y)
obj-$(CONFIG_INET) += usb_ecm.o ccomp_dev.o
endif
