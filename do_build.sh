#!/bin/bash
set -e

all_devs=("r9s")

# Wrap to ckbuild.sh
export WP=${WP:-$(realpath $PWD/../)}

if [ -z "$1" ]; then
    echo "ERROR: Please specify device or 'all' to build!"
    exit 1
fi

arg_target="$1"
shift

if [[ "$arg_target" == "all" ]]; then
    echo -e "\n==> Selecting all valid targets: \"${all_devs[*]}\""
    devices_to_process=("${all_devs[@]}")
else
    devices_to_process=("$arg_target")
fi

for device_name in "${devices_to_process[@]}"; do
    echo -e "\n==> Building target: \"$device_name\""
    ./kernel_build/ckbuild.sh "$device_name" "$@"
done

echo "All targets built."
