# SPDX-License-Identifier: GPL-2.0-only
# 手工编译（需要当前运行内核的 headers）
obj-m += toufu_hwmon.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

install: all
	install -D -m 644 toufu_hwmon.ko /lib/modules/$(shell uname -r)/extra/toufu_hwmon.ko
	depmod -a

# 把驱动源码和脚本同步到固件的虚拟盘目录（需在仓库里执行，不是目标机上）
sync:
	python3 ../firmware-net/tools/sync-usb-dist.py --linux

.PHONY: all clean install sync
