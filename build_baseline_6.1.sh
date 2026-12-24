#!/usr/bin/env bash
# ==============================================================================
# EscapeV Kernel 6.1 - Phase 1 Baseline Build Script (Opsi A: Minimal Viable Port)
# Target  : POCO X4 Pro 5G / Redmi Note 11 Pro 5G (veux / peux - SM6375 Blair)
# Kernel  : Linux 6.1.182 (Onefac sm6375 / GKI-ACK)
# Usage   :
#   ./build_baseline_6.1.sh
#   KERNEL_DIR=/home/rdx/kernel/source/sm6375-6.1/kernel/xiaomi/sm6375 \
#   DT_DIR=/home/rdx/kernel/source/sm6375-6.1/kernel/xiaomi/sm6375-devicetrees \
#   MODULES_DIR=/home/rdx/kernel/source/sm6375-6.1/kernel/xiaomi/sm6375-modules \
#   DEVICE_DIR=/home/rdx/kernel/source/sm6375-6.1/device/xiaomi/veux \
#   PACKAGE_AK3=1 ./build_baseline_6.1.sh
# ==============================================================================
set -euo pipefail

# --- Configurable Environment Variables ---------------------------------------
KERNEL_DIR="${KERNEL_DIR:-$PWD}"
OUT_DIR="${OUT_DIR:-$KERNEL_DIR/out}"
STAGING_DIR="${STAGING_DIR:-$OUT_DIR/phase1_artifacts}"
MOD_STAGING_DIR="${MOD_STAGING_DIR:-$OUT_DIR/modules_staging}"

# External Onefac trees (auto-detect sibling directories if unset)
PARENT_DIR="$(cd "$KERNEL_DIR/.." && pwd)"
DT_DIR="${DT_DIR:-$PARENT_DIR/sm6375-devicetrees}"
MODULES_DIR="${MODULES_DIR:-$PARENT_DIR/sm6375-modules}"
DEVICE_DIR="${DEVICE_DIR:-}"

# Toolchain configuration (set LLVM_DIR to folder containing clang, or use PATH)
LLVM_DIR="${LLVM_DIR:-}"
CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
CROSS_COMPILE_ARM32="${CROSS_COMPILE_ARM32:-arm-linux-gnueabi-}"

# Build options
JOBS="${JOBS:-$(nproc)}"
MERGE_BUILTIN="${MERGE_BUILTIN:-1}"   # 1 = force =y (-y, default for monolithic ROM), 0 = keep =m
BUILD_OOT_MODULES="${BUILD_OOT_MODULES:-1}" # 1 = build 26 Onefac sm6375-modules in order
CLEAN_OUT="${CLEAN_OUT:-0}"           # 1 = rm -rf "$OUT_DIR" before build
PACKAGE_AK3="${PACKAGE_AK3:-0}"       # 1 = package AnyKernel3 zip if .github/anykernel3 exists
MAX_IMAGE_MIB="${MAX_IMAGE_MIB:-48}"  # Bootloader size ceiling guard (~48 MiB)

# Exact Onefac/android_device_xiaomi_veux BoardConfig.mk dependency order
EXT_MODULES=(
    "qcom/opensource/mmrm-driver"
    "qcom/opensource/video-driver"
    "qcom/opensource/mm-drivers/hw_fence"
    "qcom/opensource/mm-drivers/sync_fence"
    "qcom/opensource/mm-drivers/msm_ext_display"
    "qcom/opensource/securemsm-kernel"
    "qcom/opensource/camera-kernel"
    "qcom/opensource/display-drivers/msm"
    "qcom/opensource/dsp-kernel"
    "qcom/opensource/audio-kernel-legacy"
    "qcom/opensource/graphics-kernel"
    "qcom/opensource/touch-drivers"
    "qcom/opensource/datarmnet-ext/mem"
    "qcom/opensource/dataipa/drivers/platform/msm"
    "qcom/opensource/datarmnet/core"
    "qcom/opensource/datarmnet-ext/aps"
    "qcom/opensource/datarmnet-ext/offload"
    "qcom/opensource/datarmnet-ext/shs"
    "qcom/opensource/datarmnet-ext/perf"
    "qcom/opensource/datarmnet-ext/perf_tether"
    "qcom/opensource/datarmnet-ext/sch"
    "qcom/opensource/datarmnet-ext/wlan"
    "qcom/opensource/wlan/platform"
    "qcom/opensource/wlan/qcacld-3.0/.wlan"
    "qcom/opensource/bt-kernel"
    "nxp/opensource/driver"
)

# Reproducible metadata
export ARCH=arm64
export SUBARCH=arm64
export KBUILD_BUILD_USER="${KBUILD_BUILD_USER:-hiro}"
export KBUILD_BUILD_HOST="${KBUILD_BUILD_HOST:-ubuntu-22.04-wsl}"
export KBUILD_BUILD_VERSION="${KBUILD_BUILD_VERSION:-1}"

# --- Logging Helpers ----------------------------------------------------------
log_info()  { printf '\033[1;34m[INFO]\033[0m %s\n' "$*"; }
log_ok()    { printf '\033[1;32m[ OK ]\033[0m %s\n' "$*"; }
log_warn()  { printf '\033[1;33m[WARN]\033[0m %s\n' "$*"; }
log_error() { printf '\033[1;31m[ERR ]\033[0m %s\n' "$*" >&2; }

# Restore original arch/arm64/boot/dts/vendor if temporarily swapped
VENDOR_DTS_PATH="$KERNEL_DIR/arch/arm64/boot/dts/vendor"
VENDOR_DTS_BACKUP=""
cleanup() {
    if [[ -n "$VENDOR_DTS_BACKUP" && -d "$VENDOR_DTS_BACKUP" ]]; then
        rm -f "$VENDOR_DTS_PATH"
        mv "$VENDOR_DTS_BACKUP" "$VENDOR_DTS_PATH"
        log_info "Mengembalikan arch/arm64/boot/dts/vendor ke kondisi awal."
    fi
}
trap cleanup EXIT

# --- Step 0: Validate Environment & Toolchain ---------------------------------
if [[ ! -f "$KERNEL_DIR/Makefile" || ! -f "$KERNEL_DIR/arch/arm64/configs/gki_defconfig" ]]; then
    log_error "KERNEL_DIR ($KERNEL_DIR) tidak valid. Jalankan dari root repo EscapeV-Kernel atau set KERNEL_DIR."
    exit 1
fi

if [[ -n "$LLVM_DIR" ]]; then
    if [[ -x "$LLVM_DIR/bin/clang" ]]; then
        export PATH="$LLVM_DIR/bin:$PATH"
    elif [[ -x "$LLVM_DIR/clang" ]]; then
        export PATH="$LLVM_DIR:$PATH"
    else
        log_error "Binary clang tidak ditemukan di LLVM_DIR=$LLVM_DIR"
        exit 1
    fi
fi

for tool in clang ld.lld llvm-ar llvm-nm llvm-objcopy llvm-objdump llvm-strip bc bison flex python3 modinfo; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        log_error "Tool wajib tidak ditemukan di PATH: $tool"
        exit 1
    fi
done

log_info "Kernel source : $KERNEL_DIR"
log_info "Output dir    : $OUT_DIR"
log_info "Clang version : $(clang --version | head -n1)"
log_info "Jobs          : $JOBS | MERGE_BUILTIN=$MERGE_BUILTIN | BUILD_OOT_MODULES=$BUILD_OOT_MODULES"

if [[ "$CLEAN_OUT" == "1" ]]; then
    log_warn "Membersihkan direktori output: $OUT_DIR"
    rm -rf "$OUT_DIR"
fi
mkdir -p "$OUT_DIR" "$STAGING_DIR" "$MOD_STAGING_DIR"

# Wire Onefac sm6375-devicetrees into arch/arm64/boot/dts/vendor if available
if [[ -d "$DT_DIR/qcom" ]]; then
    if [[ ! -L "$VENDOR_DTS_PATH" ]]; then
        VENDOR_DTS_BACKUP="${VENDOR_DTS_PATH}.orig.$$"
        mv "$VENDOR_DTS_PATH" "$VENDOR_DTS_BACKUP"
        ln -s "$DT_DIR" "$VENDOR_DTS_PATH"
        log_ok "Menautkan sm6375-devicetrees ($DT_DIR) ke arch/arm64/boot/dts/vendor"
    else
        log_info "arch/arm64/boot/dts/vendor sudah berupa symlink: $(readlink -f "$VENDOR_DTS_PATH")"
    fi
else
    log_warn "DT_DIR ($DT_DIR) tidak ditemukan; memakai dts/vendor bawaan repo (tanpa overlay veux-sm6375)."
fi

# Stage OOT dt-bindings headers (e.g. msm-camera.h, ipclite-signals.h) for dtbs build
if [[ -d "$MODULES_DIR" ]]; then
    while IFS= read -r -d '' hdr; do
        cp -f "$hdr" "$KERNEL_DIR/include/dt-bindings/"
    done < <(find "$MODULES_DIR" -type f -path '*/dt-bindings/*.h' -print0)
    log_ok "Header dt-bindings dari sm6375-modules disalin ke include/dt-bindings/."
fi

MAKE_ARGS=(
    -C "$KERNEL_DIR"
    O="$OUT_DIR"
    ARCH=arm64
    SUBARCH=arm64
    CC=clang
    LLVM=1
    LLVM_IAS=1
    CROSS_COMPILE="$CROSS_COMPILE"
    CROSS_COMPILE_ARM32="$CROSS_COMPILE_ARM32"
)

# --- Step 1 & 2: Merge Defconfig (gki + blair + veux) -------------------------
BLAIR_CFG="$KERNEL_DIR/arch/arm64/configs/vendor/blair_GKI.config"
VEUX_CFG="$KERNEL_DIR/arch/arm64/configs/vendor/veux_GKI.config"
MERGE_SCRIPT="$KERNEL_DIR/scripts/kconfig/merge_config.sh"

for f in "$BLAIR_CFG" "$VEUX_CFG" "$MERGE_SCRIPT"; do
    [[ -f "$f" ]] || { log_error "File konfigurasi tidak ditemukan: $f"; exit 1; }
done

log_info "Membuat base gki_defconfig..."
make "${MAKE_ARGS[@]}" gki_defconfig

MERGE_FLAGS=(-m -r -O "$OUT_DIR")
if [[ "$MERGE_BUILTIN" == "1" ]]; then
    log_warn "MERGE_BUILTIN=1 aktif: semua opsi =m akan dipaksa menjadi =y."
    MERGE_FLAGS+=(-y)
fi

log_info "Menggabungkan blair_GKI.config + veux_GKI.config..."
(
    cd "$KERNEL_DIR"
    "$MERGE_SCRIPT" "${MERGE_FLAGS[@]}" "$OUT_DIR/.config" \
        arch/arm64/configs/vendor/blair_GKI.config \
        arch/arm64/configs/vendor/veux_GKI.config
)

# Baseline compatibility guards (Phase 1 & early Phase 2 readiness)
"$KERNEL_DIR/scripts/config" --file "$OUT_DIR/.config" \
    -d LOCALVERSION_AUTO \
    -e MEMCG \
    -e TMPFS_XATTR \
    -e TMPFS_POSIX_ACL \
    -e MODULES \
    -e MODULE_UNLOAD

log_info "Menjalankan olddefconfig..."
make "${MAKE_ARGS[@]}" olddefconfig

for cfg in CONFIG_TARGET_PRODUCT_VEUX=y CONFIG_ARCH_BLAIR=y CONFIG_MODULES=y CONFIG_MEMCG=y; do
    if ! grep -q "^${cfg}$" "$OUT_DIR/.config"; then
        log_error "Konfigurasi wajib tidak aktif setelah olddefconfig: $cfg"
        exit 1
    fi
done
log_ok "Defconfig terverifikasi."

# --- Step 3: Build Image, DTBs, and In-Tree Modules ---------------------------
log_info "Membangun Image, dtbs, dan in-tree modules..."
make "${MAKE_ARGS[@]}" -j"$JOBS" KCFLAGS="-Wno-error" DTC_FLAGS="-@" Image.gz dtbs modules

IMAGE_PATH="$OUT_DIR/arch/arm64/boot/Image.gz"
[[ -f "$IMAGE_PATH" ]] || { log_error "Build gagal: $IMAGE_PATH tidak ditemukan."; exit 1; }

KERNEL_RELEASE="$(cat "$OUT_DIR/include/config/kernel.release")"
IMAGE_BYTES="$(stat -c%s "$IMAGE_PATH")"
IMAGE_MIB=$(( (IMAGE_BYTES + 1048575) / 1048576 ))

log_ok "Kernel release : $KERNEL_RELEASE"
log_ok "Ukuran Image   : ${IMAGE_MIB} MiB (${IMAGE_BYTES} bytes)"

if (( IMAGE_MIB >= MAX_IMAGE_MIB )); then
    log_warn "Ukuran Image (${IMAGE_MIB} MiB) mendekati/melewati batas bootloader (${MAX_IMAGE_MIB} MiB)!"
fi

# --- Step 4: Install In-Tree Modules & Build 26 Onefac OOT Modules ------------
log_info "Menginstal in-tree modules ke $MOD_STAGING_DIR..."
rm -rf "$MOD_STAGING_DIR"
mkdir -p "$MOD_STAGING_DIR"
make "${MAKE_ARGS[@]}" INSTALL_MOD_PATH="$MOD_STAGING_DIR" INSTALL_MOD_STRIP=1 modules_install

if [[ "$BUILD_OOT_MODULES" == "1" && -d "$MODULES_DIR" ]]; then
    log_info "Membangun 26 out-of-tree modules dari: $MODULES_DIR"
    EXTRA_SYMVERS=""
    OOT_BUILT=0
    OOT_SKIPPED=0

    for rel_mod in "${EXT_MODULES[@]}"; do
        MOD_PATH="$MODULES_DIR/$rel_mod"
        if [[ ! -d "$MOD_PATH" ]]; then
            log_warn "Submodul tidak ditemukan (dilewati): $rel_mod"
            OOT_SKIPPED=$((OOT_SKIPPED + 1))
            continue
        fi
        MOD_FLAGS=()
        case "$rel_mod" in
            "qcom/opensource/display-drivers/msm")
                MOD_FLAGS+=(DISPLAY_ROOT="$MODULES_DIR/qcom/opensource/display-drivers" CONFIG_DRM_MSM=m)
                ;;
            "qcom/opensource/graphics-kernel")
                MOD_FLAGS+=(CONFIG_QCOM_KGSL=m BOARD_PLATFORM=blair MODNAME=msm_kgsl KGSL_PATH="$MODULES_DIR/qcom/opensource/graphics-kernel")
                ;;
            "qcom/opensource/touch-drivers")
                MOD_FLAGS+=(TOUCH_ROOT="$MODULES_DIR/qcom/opensource/touch-drivers" MODNAME=touch_dlkm)
                ;;
        esac
        log_info "Building OOT module: $rel_mod"
        if make "${MAKE_ARGS[@]}" -j"$JOBS" \
            KERNEL_SRC="$KERNEL_DIR" \
            M="$MOD_PATH" \
            KBUILD_EXTRA_SYMBOLS="$EXTRA_SYMVERS" \
            KCFLAGS="-Wno-error" \
            "${MOD_FLAGS[@]}" \
            modules; then
            make "${MAKE_ARGS[@]}" \
                KERNEL_SRC="$KERNEL_DIR" \
                M="$MOD_PATH" \
                KBUILD_EXTRA_SYMBOLS="$EXTRA_SYMVERS" \
                "${MOD_FLAGS[@]}" \
                INSTALL_MOD_PATH="$MOD_STAGING_DIR" \
                INSTALL_MOD_STRIP=1 \
                modules_install
            if [[ -f "$MOD_PATH/Module.symvers" ]]; then
                EXTRA_SYMVERS="${EXTRA_SYMVERS:+$EXTRA_SYMVERS }$MOD_PATH/Module.symvers"
            fi
            OOT_BUILT=$((OOT_BUILT + 1))
        else
            log_warn "OOT module gagal dibangun (dilewati): $rel_mod"
            OOT_SKIPPED=$((OOT_SKIPPED + 1))
        fi
    done
    log_ok "Out-of-tree modules selesai: $OOT_BUILT dibangun, $OOT_SKIPPED dilewati."
elif [[ "$BUILD_OOT_MODULES" == "1" ]]; then
    log_warn "MODULES_DIR ($MODULES_DIR) tidak ditemukan; melewati out-of-tree modules."
fi

# --- Step 5: Verify vermagic & First-Stage Module Coverage --------------------
log_info "Memverifikasi vermagic semua modul (.ko) terhadap kernel release: $KERNEL_RELEASE"
KO_COUNT=0
MISMATCH_COUNT=0

while IFS= read -r -d '' ko; do
    KO_COUNT=$((KO_COUNT + 1))
    VERMAGIC="$(/usr/sbin/modinfo -F vermagic "$ko" 2>/dev/null || true)"
    if [[ -z "$VERMAGIC" ]]; then
        VERMAGIC="$(strings "$ko" | grep -m1 "^vermagic=" | cut -d= -f2- || true)"
    fi
    if [[ -z "$VERMAGIC" ]]; then
        log_warn "Field vermagic kosong pada $ko (dilewati)."
    elif [[ "$VERMAGIC" != "$KERNEL_RELEASE "* ]]; then
        log_error "Vermagic tidak cocok pada $ko -> '$VERMAGIC' (harapan prefix: '$KERNEL_RELEASE ')"
        MISMATCH_COUNT=$((MISMATCH_COUNT + 1))
    fi
done < <(find "$MOD_STAGING_DIR" -type f -name '*.ko' -print0)

if (( MISMATCH_COUNT > 0 )); then
    log_error "Ditemukan $MISMATCH_COUNT modul dengan vermagic tidak cocok!"
    exit 1
fi
log_ok "Verifikasi vermagic lulus ($KO_COUNT modul .ko cocok dengan $KERNEL_RELEASE)."

if [[ -n "$DEVICE_DIR" && -f "$DEVICE_DIR/modules/modules.load.first_stage" ]]; then
    log_info "Mengecek cakupan modules.load.first_stage dari $DEVICE_DIR..."
    MISSING_FS=0
    while IFS= read -r mod_name; do
        [[ -z "$mod_name" || "$mod_name" == \#* ]] && continue
        if ! find "$MOD_STAGING_DIR" -type f -name "$mod_name" | grep -q .; then
            log_warn "First-stage module belum ada sebagai .ko (cek apakah built-in =y): $mod_name"
            MISSING_FS=$((MISSING_FS + 1))
        fi
    done < "$DEVICE_DIR/modules/modules.load.first_stage"
    log_info "Cek first-stage selesai (tidak ditemukan sebagai .ko: $MISSING_FS)."
fi

# --- Step 6: Stage Artifacts (Image, DTB/DTBO, Modules) -----------------------
cp -f "$IMAGE_PATH" "$STAGING_DIR/Image.gz"

DTB_VEUX="$OUT_DIR/arch/arm64/boot/dts/vendor/qcom/blair-veux-sm6375-overlay.dtb"
DTBO_VEUX="$OUT_DIR/arch/arm64/boot/dts/vendor/qcom/veux-sm6375-overlay.dtbo"
DTB_BLAIR="$OUT_DIR/arch/arm64/boot/dts/vendor/qcom/blair.dtb"
SELECTED_DTB=""

if [[ -f "$DTB_VEUX" ]]; then
    SELECTED_DTB="$DTB_VEUX"
    cp -f "$DTB_VEUX" "$STAGING_DIR/dtb"
    log_ok "DTB veux overlay ditemukan: $DTB_VEUX"
elif [[ -f "$DTB_BLAIR" ]]; then
    SELECTED_DTB="$DTB_BLAIR"
    cp -f "$DTB_BLAIR" "$STAGING_DIR/dtb"
    log_warn "blair-veux-sm6375-overlay.dtb tidak ditemukan; memakai fallback blair.dtb."
else
    log_warn "Tidak ada DTB blair/veux yang ditemukan di $OUT_DIR/arch/arm64/boot/dts/vendor/qcom/."
fi

if [[ -f "$DTBO_VEUX" ]]; then
    cp -f "$DTBO_VEUX" "$STAGING_DIR/veux-sm6375-overlay.dtbo"
    log_ok "DTBO veux tersimpan: $STAGING_DIR/veux-sm6375-overlay.dtbo"
fi

tar -C "$MOD_STAGING_DIR" -czf "$STAGING_DIR/modules-${KERNEL_RELEASE}.tar.gz" .
log_ok "Arsip modul tersimpan di: $STAGING_DIR/modules-${KERNEL_RELEASE}.tar.gz"

# --- Optional: Package AnyKernel3 Zip -----------------------------------------
if [[ "$PACKAGE_AK3" == "1" ]]; then
    if [[ -d "$KERNEL_DIR/.github/anykernel3" && -n "$SELECTED_DTB" ]]; then
        AK3_WORK="$OUT_DIR/ak3_work"
        rm -rf "$AK3_WORK"
        cp -a "$KERNEL_DIR/.github/anykernel3" "$AK3_WORK"
        cp -f "$IMAGE_PATH" "$AK3_WORK/Image.gz"
        cp -f "$SELECTED_DTB" "$AK3_WORK/dtb"
        sed -i "s|^kernel.string=.*|kernel.string=EscapeV-6.1-Baseline (${KERNEL_RELEASE})|" "$AK3_WORK/anykernel.sh"
        sed -i 's|^erase_dtbo;|#erase_dtbo;  # disabled for Phase 1 baseline safety|' "$AK3_WORK/anykernel.sh"

        ZIP_NAME="EscapeV-6.1-Baseline-$(date +%Y%m%d).zip"
        (cd "$AK3_WORK" && zip -9 -r -q "$STAGING_DIR/$ZIP_NAME" . -x '.*')
        sha256sum "$STAGING_DIR/$ZIP_NAME" | tee "$STAGING_DIR/$ZIP_NAME.sha256"
        log_ok "AnyKernel3 zip siap: $STAGING_DIR/$ZIP_NAME"
    else
        log_warn "PACKAGE_AK3=1 dilewati karena .github/anykernel3 atau DTB tidak tersedia."
    fi
fi

log_ok "Phase 1 Baseline Build selesai! Semua output ada di: $STAGING_DIR"