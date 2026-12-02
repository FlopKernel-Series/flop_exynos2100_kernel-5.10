packing() {
    if [ "$DO_TAR" != "1" ]; then
        return
    fi

    echo -e "\n$(log_info "Building TAR packages...")"
    cd "$TMPDIR"

    rm -f "$TAR_PATH_ONEUI"
    lz4 -c -12 -B6 --content-size "$OUT_BOOTIMG_ONEUI" > boot.img.lz4 2>/dev/null
    lz4 -c -12 -B6 --content-size "$OUT_VENDORBOOTIMG" > vendor_boot.img.lz4 2>/dev/null
    tar -cf "$TAR_PATH_ONEUI" boot.img.lz4 vendor_boot.img.lz4
    rm -f boot.img.lz4 vendor_boot.img.lz4
    echo -e "$(log_info "Output: $TAR_PATH_ONEUI")"

    if [ -f "$OUT_DTBOIMAGE" ]; then
        rm -f "$TAR_PATH_DTBO"
        lz4 -c -12 -B6 --content-size "$OUT_DTBOIMAGE" > dtbo.img.lz4 2>/dev/null
        tar -cf "$TAR_PATH_DTBO" dtbo.img.lz4
        rm -f dtbo.img.lz4
        echo -e "$(log_info "Output: $TAR_PATH_DTBO")"
    fi

    cd "$KDIR"
}
