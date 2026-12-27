NebulaOS - RAM boot disk (works on any PC, no new drivers)
==========================================================
GRUB loads a small FAT32 disk image (/bin programs) into RAM as a multiboot module.
If the IDE disk has no FAT32, the kernel uses that image as drive 0.
Dev flow with -drive disk.img is unchanged: the IDE disk keeps priority.

Install (from project root):
  unzip -o NebulaOS-bootdisk.zip   (or: patch -p1 < bootdisk.patch)
  sudo apt install dosfstools mtools fdisk      # needed once
  make clean && make
  ./make_iso.sh
  sudo dd if=nebula.iso of=/dev/sdX bs=4M conv=fsync status=progress

Notes:
- The image is in RAM (40 MB, SIZE_MB=.. to change): files saved at runtime are lost at power off.
- Extra files in ./bootdisk/ are copied into the image root.
- A real FAT32 volume is mounted READ-ONLY unless its label is NEBULA.
- If the tools are missing, the ISO still builds (without the image).
