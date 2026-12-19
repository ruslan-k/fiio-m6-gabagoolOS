# Out-of-tree build against the configured R1 kernel tree (4.4.94+):
#   make -C <kernel tree> M=$PWD ARCH=mips CROSS_COMPILE=<mipsel toolchain>- modules
# build-support/r1-local/build-cable-wake.sh does it in the r1build VM.
obj-m := cable_wake.o

# gpio_set_func and param_gpio_ops come from the stock utils.ko.
KBUILD_EXTRA_SYMBOLS := $(KBUILD_EXTMOD)/hiby.symvers
