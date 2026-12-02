resolve_dtb_input() {
    if [ -f "$IN_DTB" ]; then
        printf '%s\n' "$IN_DTB"
        return 0
    fi

    local dtb
    dtb=$(find "$OUTDIR/arch/arm64/boot/dts" \
        \( -name 'exynos2100*.dtb' -o -name 'r9s*.dtb' \) \
        -type f | sort | head -n 1)

    if [ -n "$dtb" ]; then
        printf '%s\n' "$dtb"
        return 0
    fi

    return 1
}

build_images() {
    local DTB_INPUT
    local MONTH

    MONTH="$(date +%Y-%m)"
    DTB_INPUT="$(resolve_dtb_input)" || {
        log_err "Unable to locate a built DTB for Exynos 2100"
        exit 1
    }

    local BOOT_OS_VERSION="${BOOT_OS_VERSION:-16.0.0}"
    local BOOT_OS_PATCH_LEVEL="${BOOT_OS_PATCH_LEVEL:-$MONTH}"
    local BOOT_HEADER_VERSION="${BOOT_HEADER_VERSION:-3}"
    local VENDOR_CMDLINE="${VENDOR_CMDLINE:-loop.max_part=7}"

    echo -e "\n$(log_info "Building dtb image...")"
    python3 "$MKDTBOIMG" create "$OUT_DTBIMAGE" --custom0=0x00000000 --custom1=0xff000000 --version=0 --page_size=2048 "$DTB_INPUT" || exit 1

    local DTBO_FILES=("$IN_DTBO_DIR"/*.dtbo)
    if [ -f "${DTBO_FILES[0]}" ]; then
        echo -e "$(log_info "Building dtbo image...")"
        local DTBO_ARGS=()
        local dtbo_file hw_min hw_max
        for dtbo_file in "${DTBO_FILES[@]}"; do
            hw_min=$(fdtget "$dtbo_file" / dtbo-hw_rev 2>/dev/null || echo "0")
            hw_max=$(fdtget "$dtbo_file" / dtbo-hw_rev_end 2>/dev/null || echo "$hw_min")
            DTBO_ARGS+=("$dtbo_file" "--custom0=$((hw_min << 24))" "--custom1=$((hw_max << 24))")
        done
        python3 "$MKDTBOIMG" create "$OUT_DTBOIMAGE" --page_size=2048 "${DTBO_ARGS[@]}" || exit 1
    else
        log_warn "No DTBO overlays found in $IN_DTBO_DIR, the TAR will not carry one"
    fi

    echo -e "$(log_info "Building OneUI boot image...")"
    python3 "$MKBOOTIMG" --header_version "$BOOT_HEADER_VERSION" \
        --kernel "$OUT_KERNEL" \
        --output "$OUT_BOOTIMG_ONEUI" \
        --ramdisk "$PREBUILT_RAMDISK" \
        --os_version "$BOOT_OS_VERSION" \
        --os_patch_level "$BOOT_OS_PATCH_LEVEL" || exit 1
    echo -e "$(log_info "OneUI boot.img created!")"

    echo -e "$(log_info "Building vendor_boot image...")"
    cd "$RAMDISK_DIR"
    find . | cpio --quiet -o -H newc -R root:root | gzip -9 > "../ramdisk.cpio.gz"
    cd ..

    python3 "$MKBOOTIMG" --header_version "$BOOT_HEADER_VERSION" \
        --vendor_boot "$OUT_VENDORBOOTIMG" \
        --vendor_cmdline "$VENDOR_CMDLINE" \
        --dtb "$OUT_DTBIMAGE" \
        --vendor_ramdisk "$(pwd)/ramdisk.cpio.gz" \
        --os_version "$BOOT_OS_VERSION" \
        --os_patch_level "$BOOT_OS_PATCH_LEVEL" || exit 1

    cd "$KDIR"
    echo -e "$(log_info "Done!")"
}
