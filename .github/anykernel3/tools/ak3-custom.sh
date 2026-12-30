### AnyKernel custom methods
## dereference23@github.com

# Pertahankan cmdline vendor_boot bawaan ROM sambil membersihkan sisa flag kernel custom
# lama dan duplikasi key, lalu tambahkan key wajib dari $AKHOME/cmdline jika belum ada.
check_cmdline() {
  [ -f "$AKHOME/cmdline" ] || return 0;
  [ -f "$SPLITIMG/header" ] || return 0;

  local orig merged arg key tok exists;
  orig=$(grep -m1 '^cmdline=' "$SPLITIMG/header" | cut -d= -f2-);
  merged="";

  for tok in $orig; do
    key=${tok%%=*};
    case "$key" in
      rcupdate.rcu_expedited|rcu_nocbs|kpti|noirqdebug|log_buf_len|printk.devkmsg|loglevel|ignore_loglevel|initcall_debug|panic|cgroup_disable)
        continue ;;
    esac;
    exists=0;
    for arg in $merged; do
      if [ "${arg%%=*}" = "$key" ]; then
        exists=1;
        break;
      fi;
    done;
    [ "$exists" -eq 0 ] && merged="${merged:+$merged }$tok";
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
  ui_print " " "Cmdline cleaned and preserved.";
}

check_vendor_hals() {
  local dtb_patched=0;
  grep -q "/vendor " /proc/mounts || mount /vendor;
  if [ $? -eq 0 ]; then
    if grep -qs is_miuicamera_app /vendor/lib/hw/audio.primary.*.so; then
      ui_print " " "Stock Audio HAL detected.";
      fdtput $AKHOME/dtb /soc/qcom,msm-audio-apr/qcom,q6core-audio/sound qcom,aw88261-model -d;
      fdtput $AKHOME/dtb /soc/qcom,msm-audio-apr/qcom,q6core-audio/sound qcom,fs1962-model -d;
      dtb_patched=1;
    fi;
    if grep -qs displayfeature /vendor/bin/hw/vendor.qti.hardware.display.composer-service; then
      ui_print " " "Stock Display HAL detected.";
      fdtput $AKHOME/dtb /soc/qcom,mdss_mdp@5e00000/qcom,mdss_dsi_k6s_38_0c_0a_fhdp_dsc_vid qcom,mdss-pan-physical-width-dimension 695;
      fdtput $AKHOME/dtb /soc/qcom,mdss_mdp@5e00000/qcom,mdss_dsi_k6s_38_0c_0a_fhdp_dsc_vid qcom,mdss-pan-physical-height-dimension 1546;
      dtb_patched=1;
    fi;
    if grep -qs -E "board_id=S88006AA1|board_id=S88106BA1" /proc/cmdline && grep -qs pn553 /vendor/etc/libnfc-*.conf; then
      ui_print " " "Stock NFC config detected.";
      fdtput $AKHOME/dtb /soc/i2c@4c90000/nq@28 compatible qcom,nq-nci-pn557 -t s;
      dtb_patched=1;
    fi;
    if [ -e /vendor/lib64/hw/consumerir.default.so -o -e /vendor/lib64/hw/consumerir.holi.so ]; then
      ui_print " " "Stock IR HAL detected.";
      fdtput $AKHOME/dtb /soc/spi@4c84000/irled@0 compatible ir-spi-xiaomi -t s;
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

erase_dtbo() {
  dd if=/dev/zero of=/dev/block/by-name/dtbo$SLOT conv=fsync count=1 bs=$(blockdev --getsize64 /dev/block/by-name/dtbo$SLOT);
}
