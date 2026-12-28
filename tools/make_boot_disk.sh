#!/usr/bin/env bash
# Builds iso/boot/nebula-disk.img.gz: a small FAT32 disk (MBR + one partition, label NEBULA)
# that GRUB loads into RAM at boot (see iso/boot/grub/grub.cfg).  The kernel then has its
# files (/bin/hello ...) on any PC, with no disk or USB driver needed.
#
# What goes into the disk:
#   bootdisk/                         copied as it is   (bootdisk/bin/foo  ->  /bin/foo)
#   tools/NebulaOS-testprogs/out/*.elf  ->  /bin/<name> (without .elf), when that folder exists
#
# Needs: mkfs.vfat (dosfstools), mcopy (mtools), sfdisk, gzip.
set -euo pipefail
cd "$(dirname "$0")/.."

SIZE_MB="${SIZE_MB:-40}"            # FAT32 needs >= 65525 clusters: 1 sector per cluster -> ~33 MB minimum
OUT="${OUT:-iso/boot/nebula-disk.img.gz}"

for tool in mkfs.vfat mcopy sfdisk gzip; do
    command -v "$tool" >/dev/null || { echo "make_boot_disk: '$tool' is missing (apt install dosfstools mtools fdisk)"; exit 1; }
done

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
part="$work/part.img"
disk="$work/disk.img"
part_mb=$((SIZE_MB - 1))            # the first MB holds the MBR and the alignment gap (partition starts at sector 2048)

truncate -s "${part_mb}M" "$part"
mkfs.vfat -F 32 -s 1 -n NEBULA "$part" >/dev/null

mmd -i "$part" ::/bin ::/home ::/tmp 2>/dev/null || true
if [ -d bootdisk ]; then
    mcopy -i "$part" -s -Q bootdisk/* :: 2>/dev/null || true
fi
if [ -d tools/NebulaOS-testprogs/out ]; then
    for f in tools/NebulaOS-testprogs/out/*.elf; do
        [ -e "$f" ] || continue
        mcopy -i "$part" -o "$f" "::/bin/$(basename "$f" .elf)"
    done
fi
# user space programs (userland/): built here, installed in /bin
make -C userland >/dev/null || echo "make_boot_disk: userland build failed, skipping" >&2
for f in userland/out/*.elf; do
    [ -e "$f" ] || continue
    mcopy -i "$part" -o "$f" "::/bin/$(basename "$f" .elf)"
done

truncate -s "${SIZE_MB}M" "$disk"
echo 'start=2048, type=c' | sfdisk --quiet "$disk"
dd if="$part" of="$disk" bs=1M seek=1 conv=notrunc status=none

mkdir -p "$(dirname "$OUT")"
gzip -9 -c "$disk" > "$OUT"
echo "make_boot_disk: $OUT ($(du -h "$OUT" | cut -f1) compressed, ${SIZE_MB} MB in RAM)"
