#!/usr/bin/env bash
# Build the SM8350 6.18 Image with every board device tree embedded.
#   FEATHER_OUT   output directory (default: ../out-6.18)
#   FEATHER_JOBS  parallel jobs (default: 16)
#   FEATHER_BRINGUP=1  add the early RAM log and hypervisor watchdog
set -euo pipefail
K="$(cd "$(dirname "$0")/.." && pwd)"
O="${FEATHER_OUT:-$K/../out-6.18}"; mkdir -p "$O/fdt"; O="$(cd "$O" && pwd)"
BOARDS=(lemonadep martini)
DTS="$K/arch/arm64/boot/dts/qcom"
TABLE="$K/arch/arm64/kernel/sm8350-dtb-table.inc"

# KernelSU is a submodule, so changes to it are kept as patches here.
for p in "$K"/feather/patches/kernelsu-*.patch; do
	patch -d "$K/KernelSU" -p1 -N --dry-run -s < "$p" > /dev/null 2>&1 || continue
	patch -d "$K/KernelSU" -p1 -N -s < "$p"
done

dtbs=()
for b in "${BOARDS[@]}"; do
	(cd "$DTS" && cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp "sm8350-oneplus-$b.dts") |
		dtc -q -I dts -O dtb -o "$O/fdt/sm8350-oneplus-$b.dtb" -
	dtbs+=("$O/fdt/sm8350-oneplus-$b.dtb")
done
python3 -I "$K/tools/sm8350/gen_fdt_table.py" --out "$O/fdt/table.inc" "${dtbs[@]}"
cmp -s "$O/fdt/table.inc" "$TABLE" || cp "$O/fdt/table.inc" "$TABLE"

# An empty LOCALVERSION keeps the "+" of untagged commits out of the name.
M=(make -s -C "$K" ARCH=arm64 LLVM=1 O="$O" LOCALVERSION=)
frags=(martini_defconfig feather_618.fragment)
[ "${FEATHER_BRINGUP:-0}" = 1 ] && frags+=(sm8350_bringup.fragment)
(cd "$K/arch/arm64/configs" && cat "${frags[@]}") > "$O/fdt/config"
KCONFIG_ALLCONFIG= "${M[@]}" KCONFIG_CONFIG="$O/fdt/config" olddefconfig
cmp -s "$O/fdt/config" "$O/.config" || cp "$O/fdt/config" "$O/.config"
"${M[@]}" -j"${FEATHER_JOBS:-16}" Image
ls -l "$O/arch/arm64/boot/Image"
