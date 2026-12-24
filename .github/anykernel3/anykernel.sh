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
rm -f "$AKHOME/Image" "$AKHOME/Image.gz";
## end boot install


# vendor_boot shell variables
BLOCK=vendor_boot;

# reset for vendor_boot patching
reset_ak;

# vendor_boot install (in-place ramdisk.cpio module injection via magiskboot cpio)
split_boot;

check_cmdline;
check_vendor_hals;
install_vendor_modules;

flash_boot;
## end vendor_boot install


# dtbo install
if [ -f "$AKHOME/dtbo.img" -o -f "$AKHOME/dtbo" ]; then
  flash_generic dtbo;
else
  erase_dtbo;
fi;
## end of dtbo install

ui_print " " "Hope you enjoy using this kernel!";

