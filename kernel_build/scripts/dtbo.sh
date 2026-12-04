# shellcheck shell=bash
#
# Build stage for DTBO images
#

build_dtbo_images() {
    local dtbo_dir="$OUTDIR/arch/arm64/boot/dts/exynos/$CODENAME"
    local cfg_file="$KDIR/kernel_build/dtconfigs/${CODENAME}.cfg"
    local out_img="$IMAGES_DIR/dtbo_${CODENAME}.img"

    if [ ! -d "$dtbo_dir" ]; then
        echo -e "\n$(log_err "DTBO output directory for $CODENAME not found at $dtbo_dir!")\n"
        exit 1
    fi

    if [ ! -f "$cfg_file" ]; then
        echo -e "\n$(log_err "DTBO config file for $CODENAME not found at $cfg_file!")\n"
        exit 1
    fi

    echo -e "$(log_info "Building DTBO image for $CODENAME -> dtbo_${CODENAME}.img...")"
    python3 "$MKDTBOIMG" cfg_create "$out_img" "$cfg_file" -d "$dtbo_dir" || {
        echo -e "\n$(log_err "Failed to build DTBO image for $CODENAME!")\n"
        exit 1
    }
}
