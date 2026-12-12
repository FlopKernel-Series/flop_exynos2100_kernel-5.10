#!/bin/bash
#
# Build script for FlopKernel (Exynos 2100, 5.10 bringup).
# Based on build script for Quicksilver, by Ghostrider.
# Copyright (C) 2020-2021 Adithya R. (original version)
# Copyright (C) 2022-2025 Flopster101 (rewrite)
#
# Additional credits:
# * Gabriel2392: Logic previously used for module packaging.
# * ExtremeXT: Logic for generating modules.load on the fly.
#

## Variables
set -e

source "$(pwd)/kernel_build/lib/log.sh"

# Parse device argument
if [ -z "$1" ]; then
    echo -e "\n$(log_err "Please specify device to build!")\n"
    exit 1
fi

TARGET_DEVICE="$1"
shift

case "$TARGET_DEVICE" in
    exynos2100)
        DEFAULT_DEFCONFIG="vendor/exynos2100-perf_defconfig"
        DEVICE="Exynos 2100"
        CODENAME="exynos2100"
        DTBO_CODENAMES=("r9s" "o1s" "p3s" "t2s")
        ;;
    r9s)
        DEFAULT_DEFCONFIG="vendor/exynos2100-perf_defconfig"
        DEVICE_FRAGMENT="vendor/r9s.config"
        DEVICE="Galaxy S21 FE"
        CODENAME="r9s"
        DTBO_CODENAMES=("r9s")
        ;;
    *)
        echo -e "\n$(log_err "Unknown device: $TARGET_DEVICE (supported: exynos2100, r9s)")\n"
        exit 1
        ;;
esac

if [ ! -f "arch/arm64/configs/$DEFAULT_DEFCONFIG" ]; then
    echo -e "\n$(log_err "Defconfig not found for $TARGET_DEVICE: $DEFAULT_DEFCONFIG")\n"
    exit 1
fi

## Secrets
KERNEL_URL="${KERNEL_URL:-https://github.com/FlopKernel-Series/flop_exynos2100_kernel-5.10}"

if [ -f "../chat_ci" ] && [ -f "../bot_token" ]; then
    chat_ci_hash=$(md5sum ../chat_ci | awk '{print $1}')
    bot_token_hash=$(md5sum ../bot_token | awk '{print $1}')

    if [ "$chat_ci_hash" != "68b329da9893e34099c7d8ad5cb9c940" ] || \
       [ "$bot_token_hash" != "68b329da9893e34099c7d8ad5cb9c940" ]; then
        TELEGRAM_CHAT_ID="$(<../chat_ci)"
        TELEGRAM_BOT_TOKEN="$(<../bot_token)"
        SECRETS="1"
    else
        SECRETS="0"
    fi
else
    SECRETS="0"
fi

# Other
SECONDS=0 # Built-in bash timer
DATE="$(date '+%Y%m%d-%H%M')"
BUILD_HOST="$USER@$(hostname)"
SCRIPTS_DIR="kernel_build/scripts"

# Workspace
WP="${WP:-$(realpath "$PWD/../")}"

if [ ! -d "$WP/toolchains" ]; then
    echo -e "\n$(log_err "No toolchains directory at $WP/toolchains")\n"
    exit 1
fi

if [ ! -d drivers ]; then
    echo -e "\n$(log_err "Please execute from top-level kernel tree")\n"
    exit 1
fi

export KBUILD_BUILD_TIMESTAMP="$(LC_ALL=C date)"
export PATH="$(pwd)/kernel_build/bin:$PATH"

# Directories
KDIR="$(readlink -f .)"
USE_GCC_BINUTILS="0"
LINKER="${LINKER:-ld.lld}"

OUTDIR="$KDIR/out"
MOD_OUTDIR="$KDIR/modules_out"
TMPDIR="$KDIR/kernel_build/tmp"
IN_VBOOT="$KDIR/kernel_build/vboot"
IN_DTB="${IN_DTB:-$OUTDIR/arch/arm64/boot/dts/exynos/exynos2100.dtb}"
RAMDISK_DIR="$TMPDIR/vendor_ramdisk"
PREBUILT_RAMDISK="$KDIR/kernel_build/boot/ramdisk"
MODULES_DIR="$RAMDISK_DIR/lib/modules"
OUT_KERNEL="$OUTDIR/arch/arm64/boot/Image"
IMAGES_DIR="$KDIR/kernel_build/images"
OUT_BOOTIMG_ONEUI="$IMAGES_DIR/boot_oneui.img"
OUT_BOOTIMG_AOSP="$IMAGES_DIR/boot_aosp.img"
OUT_VENDORBOOTIMG="$IMAGES_DIR/vendor_boot.img"
OUT_DTBIMAGE="$TMPDIR/dtb.img"

# Tools
MKBOOTIMG="$(pwd)/kernel_build/mkbootimg/mkbootimg.py"
MKDTBOIMG="$(pwd)/kernel_build/dtb/mkdtboimg.py"

## Customizable vars
# Kernel version
FK_VER="v2.0.0"

# AnyKernel3 (flashable zip) repository
AK3_URL="https://github.com/FlopKernel-Series/AnyKernel3-exynos2100"
AK3_BRANCH="floppy-unity-v2"
AK3_DIR="$WP/AnyKernel3-exynos2100"

USE_CCACHE="${USE_CCACHE:-1}"
DO_TAR="${DO_TAR:-1}"
DO_ZIP="${DO_ZIP:-1}"

# Droidspaces support
DROIDSPACES=1

# Other variables
DO_CLEAN=0
DO_MENUCONFIG=0
DO_BAKA=0
DO_KSUNEXT=0
DO_FINASU=0
DO_TG=0
DO_BASHUP=0
IS_RELEASE=0
DO_REGEN=0
DO_FLTO=0
DO_QUIET=0
DEFCONFIG=$DEFAULT_DEFCONFIG

for arg in "$@"; do
    if [[ "$arg" == *m* ]]; then
        log_info "menuconfig argument passed, kernel configuration menu will be shown"
        DO_MENUCONFIG=1
    fi
    if [[ "$arg" == *s* ]]; then
        log_info "BakaSU argument passed, a BakaSU build will be made"
        DO_BAKA=1
    fi
    if [[ "$arg" == *k* ]]; then
        log_info "KernelSU-Next argument passed, a KernelSU-Next build will be made"
        DO_KSUNEXT=1
    fi
    if [[ "$arg" == *f* ]]; then
        log_info "FinaSU argument passed, a FinaSU build will be made"
        DO_FINASU=1
    fi
    if [[ "$arg" == *c* ]]; then
        log_info "clean argument passed, output directory will be wiped"
        DO_CLEAN=1
    fi
    if [[ "$arg" == *R* ]]; then
        log_info "Release argument passed, build marked as release"
        IS_RELEASE=1
    fi
    if [[ "$arg" == *t* ]]; then
        if [ "$SECRETS" = "0" ]; then
            log_warn "Telegram argument was passed, but secrets were not found. Skipping Telegram Upload"
        else
            log_info "Telegram argument passed, build will be uploaded to CI"
            DO_TG=1
        fi
    fi
    if [[ "$arg" == *b* ]]; then
        log_info "bashupload.com argument passed, build will be uploaded to bashupload.com"
        DO_BASHUP=1
    fi
    if [[ "$arg" == *r* ]]; then
        log_info "config regeneration mode"
        DO_REGEN=1
    fi
    if [[ "$arg" == *l* ]]; then
        log_info "Full-LTO argument passed"
        log_warn "Full-LTO is VERY resource heavy and may take a long time to compile"
        DO_FLTO=1
    fi
    if [[ "$arg" == *q* ]]; then
        log_info "Quiet argument passed"
        log_warn "Only errors and warnings will be shown"
        DO_QUIET=1
    fi
done

if [ "$IS_RELEASE" == "1" ]; then
    BUILD_TYPE="Release"
else
    BUILD_TYPE="Testing"
fi

## Build type
LINUX_VER=$(make kernelversion 2>/dev/null || echo "unknown")

# Check for multiple SU variants
SU_COUNT=0
[ "$DO_BAKA" == "1" ] && SU_COUNT=$((SU_COUNT + 1))
[ "$DO_KSUNEXT" == "1" ] && SU_COUNT=$((SU_COUNT + 1))
[ "$DO_FINASU" == "1" ] && SU_COUNT=$((SU_COUNT + 1))

if [ "$SU_COUNT" -gt 1 ]; then
    log_err "Multiple SU variants are mutually exclusive. Please select only one."
    exit 1
fi

if [ "$DO_BAKA" == "1" ]; then
    FK_TYPE="BakaSU-SUSFS"
    FK_TYPE_SHORT="BK"
elif [ "$DO_KSUNEXT" == "1" ]; then
    FK_TYPE="KSUNext-SUSFS"
    FK_TYPE_SHORT="KN"
elif [ "$DO_FINASU" == "1" ]; then
    FK_TYPE="FinaSU-SUSFS"
    FK_TYPE_SHORT="FS"
else
    FK_TYPE="Vanilla"
    FK_TYPE_SHORT="V"
fi

TAR_PATH_ONEUI="$KDIR/kernel_build/FloppyOneUI_${FK_VER}-${FK_TYPE}-${CODENAME}-${DATE}.tar"
TAR_PATH_AOSP="$KDIR/kernel_build/FloppyAOSP_${FK_VER}-${FK_TYPE}-${CODENAME}-${DATE}.tar"
ZIP_PATH="$KDIR/kernel_build/Floppy_${FK_VER}-${FK_TYPE}-${CODENAME}-${DATE}.zip"

echo -e "\n$(log_info "Build info:")
- Device: $DEVICE ($CODENAME)
- Addons: $FK_TYPE
- FloppyKernel version: $FK_VER
- Linux version: $LINUX_VER
- Defconfig: $DEFCONFIG
- Build date: $DATE
- Build type: $BUILD_TYPE
- Package ZIP: $([ "$DO_ZIP" -eq 1 ] && echo "Yes" || echo "No")
- Package TAR: $([ "$DO_TAR" -eq 1 ] && echo "Yes" || echo "No")
- Clean build: $([ "$DO_CLEAN" -eq 1 ] && echo "Yes" || echo "No")
"

# Clean images dir
[ -d "$IMAGES_DIR" ] && rm -rf "$IMAGES_DIR" || true
mkdir -p "$IMAGES_DIR"

# Dependencies
source "$SCRIPTS_DIR/deps.sh"

# Configure Toolchain(s)
source "$SCRIPTS_DIR/tc.sh"

# Setup other things
source "$SCRIPTS_DIR/build.sh"
source "$SCRIPTS_DIR/post.sh"
source "$SCRIPTS_DIR/images.sh"
source "$SCRIPTS_DIR/dtbo.sh"
source "$SCRIPTS_DIR/pack.sh"
source "$SCRIPTS_DIR/upload.sh"

cleanup() {
    if [ "${AK3_MANAGED:-0}" = "1" ]; then
        rm -rf "$AK3_DIR"
    fi
}

trap cleanup EXIT

prep_build() {
    if [ "$USE_CCACHE" == "1" ]; then
        log_info "Using ccache"
    fi

    echo -e "$(log_info "Compiler: $KBUILD_COMPILER_STRING")\n"
}

clean() {
    make O="$OUTDIR" clean >/dev/null 2>&1 || true
    make O="$OUTDIR" mrproper >/dev/null 2>&1 || true
    rm -rf "$MOD_OUTDIR" "$TMPDIR"
}

# Do a clean build?
if [ "$DO_CLEAN" = "1" ]; then
    clean
fi

## Run build
prep_build
build

if [ ! -f "$OUT_KERNEL" ]; then
    echo -e "\n$(log_err "Kernel files not found! Compilation failed?")\n"
    exit 1
fi

kernel_modules
build_images
build_dtbo_images
prepare_ak3
packing
echo -e "\n$(log_info "Completed in $((SECONDS / 60)) minute(s) and $((SECONDS % 60)) second(s) !")\n"
clean_tmp

upload

unset AC_DIR PC_DIR LZ_DIR SL_DIR GC_DIR ZC_DIR RV_DIR CUST_DIR KBUILD_COMPILER_STRING
