#!/usr/bin/env bash
set -e
make
cp build/nebula.elf iso/boot/nebula.elf
cmp build/nebula.elf iso/boot/nebula.elf
# RAM boot disk (optional): needs dosfstools mtools fdisk gzip. Without it the ISO still boots.
if ! bash tools/make_boot_disk.sh; then
    echo "warning: no boot disk image (install dosfstools mtools fdisk); building ISO without it"
    rm -f iso/boot/nebula-disk.img.gz
fi
grub-mkrescue -o nebula.iso iso/
echo "nebula.iso ready"
