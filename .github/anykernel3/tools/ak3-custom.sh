### AnyKernel custom methods
## dereference23@github.com

# Pertahankan seluruh cmdline vendor_boot bawaan ROM (append-only).
# Hanya menambahkan parameter dari $AKHOME/cmdline yang key-nya belum ada di ROM.
check_cmdline() {
  [ -f "$AKHOME/cmdline" ] || return 0;
  [ -f "$SPLITIMG/header" ] || return 0;

  local orig merged arg key tok exists;
  orig=$(grep -m1 '^cmdline=' "$SPLITIMG/header" | cut -d= -f2-);
  merged="";

  for tok in $orig; do
    merged="${merged:+$merged }$tok";
  done;

  while IFS= read -r arg || [ -n "$arg" ]; do
    arg=$(printf '%s' "$arg" | tr -d '\r');
    [ -z "$arg" ] && continue;
    case "$arg" in \#*) continue ;; esac;
    key=${arg%%=*};
    exists=0;
    for tok in $merged; do
      if [ "${tok%%=*}" = "$key" ]; then
        exists=1;
        break;
      fi;
    done;
    [ "$exists" -eq 0 ] && merged="${merged:+$merged }$arg";
  done < "$AKHOME/cmdline";

  sed -i '/^cmdline=/d' "$SPLITIMG/header";
  printf 'cmdline=%s\n' "$merged" >> "$SPLITIMG/header";
  ui_print " " "Cmdline preserved.";
}

check_vendor_hals() {
  local dtb_patched=0;
  grep -q "/vendor " /proc/mounts || mount /vendor;
  if [ $? -eq 0 ]; then
    if grep -qs is_miuicamera_app /vendor/lib/hw/audio.primary.*.so; then
      ui_print " " "Stock Audio HAL detected.";
      fdtput $AKHOME/dtb /soc/qcom,msm-audio-apr/qcom,q6core-audio/sound qcom,aw88261-model -d 2>/dev/null || true;
      fdtput $AKHOME/dtb /soc/qcom,msm-audio-apr/qcom,q6core-audio/sound qcom,fs1962-model -d 2>/dev/null || true;
      dtb_patched=1;
    fi;
    if grep -qs displayfeature /vendor/bin/hw/vendor.qti.hardware.display.composer-service; then
      ui_print " " "Stock Display HAL detected.";
      fdtput $AKHOME/dtb /soc/qcom,mdss_mdp@5e00000/qcom,mdss_dsi_k6s_38_0c_0a_fhdp_dsc_vid qcom,mdss-pan-physical-width-dimension 695 2>/dev/null || true;
      fdtput $AKHOME/dtb /soc/qcom,mdss_mdp@5e00000/qcom,mdss_dsi_k6s_38_0c_0a_fhdp_dsc_vid qcom,mdss-pan-physical-height-dimension 1546 2>/dev/null || true;
      dtb_patched=1;
    fi;
    if grep -qs -E "board_id=S88006AA1|board_id=S88106BA1" /proc/cmdline && grep -qs pn553 /vendor/etc/libnfc-*.conf; then
      ui_print " " "Stock NFC config detected.";
      fdtput $AKHOME/dtb /soc/i2c@4c90000/nq@28 compatible qcom,nq-nci-pn557 -t s 2>/dev/null || true;
      dtb_patched=1;
    fi;
    if [ -e /vendor/lib64/hw/consumerir.default.so -o -e /vendor/lib64/hw/consumerir.holi.so ]; then
      ui_print " " "Stock IR HAL detected.";
      fdtput $AKHOME/dtb /soc/spi@4c84000/irled@0 compatible ir-spi-xiaomi -t s 2>/dev/null || true;
      dtb_patched=1;
    fi;
    if [ -f /vendor/bin/init.kernel.post_boot-blair.sh ]; then
      sed -i 's/echo 180 > \/proc\/sys\/vm\/swappiness/echo 60 > \/proc\/sys\/vm\/swappiness/g' /vendor/bin/init.kernel.post_boot-blair.sh 2>/dev/null;
    fi;
    if [ "$dtb_patched" -eq 1 ]; then
      ui_print " " "Using patched dtb...";
    fi;
  else
      ui_print " " "Failed to mount /vendor. Using default dtb...";
  fi;
}

install_vendor_modules() {
  [ -d "$AKHOME/modules" ] || return 0;
  [ -f "$SPLITIMG/ramdisk.cpio" ] || return 0;
  local count f name;
  count=$(find "$AKHOME/modules" -maxdepth 1 -type f -name '*.ko' | wc -l);
  [ "$count" -gt 0 ] || return 0;
  ui_print " " "Injecting $count core kernel modules into vendor_boot ramdisk...";
  magiskboot cpio "$SPLITIMG/ramdisk.cpio" "rm -r lib/modules" 2>/dev/null || true;
  magiskboot cpio "$SPLITIMG/ramdisk.cpio" "mkdir 0755 lib" 2>/dev/null || true;
  magiskboot cpio "$SPLITIMG/ramdisk.cpio" "mkdir 0755 lib/modules" || abort "Failed to create lib/modules in vendor_boot ramdisk.";
  for f in "$AKHOME/modules/"*; do
    [ -f "$f" ] || continue;
    name=$(basename "$f");
    magiskboot cpio "$SPLITIMG/ramdisk.cpio" "add 0644 lib/modules/$name $f" || abort "Failed to inject module $name into vendor_boot ramdisk.";
  done;
  ui_print " " "Injected $count modules into /lib/modules cleanly.";
}

erase_dtbo() {
  dd if=/dev/zero of=/dev/block/by-name/dtbo$SLOT conv=fsync count=1 bs=$(blockdev --getsize64 /dev/block/by-name/dtbo$SLOT);
}
