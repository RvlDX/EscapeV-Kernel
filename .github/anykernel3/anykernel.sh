### AnyKernel3 Ramdisk Mod Script
## osm0sis @ xda-developers

### AnyKernel setup
# global properties
properties() { '
kernel.string=EscapeV Kernel
do.devicecheck=1
do.cleanup=1
device.name1=veux
device.name2=peux
'; } # end properties


### AnyKernel install
# boot shell variables
BLOCK=boot;
IS_SLOT_DEVICE=auto;
NO_BLOCK_DISPLAY=1;

# import functions/variables and setup patching - see for reference (DO NOT REMOVE)
. tools/ak3-core.sh;
. tools/ak3-custom.sh;

# boot install
split_boot;

flash_boot;
## end boot install


# vendor_boot shell variables
BLOCK=vendor_boot;

# reset for vendor_boot patching
reset_ak;

# vendor_boot install
dump_boot;

check_cmdline;
check_vendor_hals;
install_vendor_modules;

write_boot;
## end vendor_boot install


# dtbo install (handled by write_boot via dtbo.img if present; fallback to erase_dtbo)
if [ ! -f "$AKHOME/dtbo.img" -a ! -f "$AKHOME/dtbo" ]; then
  erase_dtbo;
fi;
## end of dtbo install

ui_print " " "Hope you enjoy using this kernel!";

