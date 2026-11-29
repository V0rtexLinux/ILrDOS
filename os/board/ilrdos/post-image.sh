#!/bin/sh
# Pós-imagem do ILrDOS (x86_64 UEFI). Substitui o post-image-efi.sh do defconfig do PC: coloca grub.cfg e as
# configurações do ILrDOS na partição BOOT (64 MB, FAT) e monta o disk.img. $1 = BINARIES_DIR.
set -eu
BINARIES_DIR="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"

# UUID do ext4 vira o PARTUUID da raiz (o grub.cfg e o genimage precisam do mesmo valor)
UUID=$(dumpe2fs "$BINARIES_DIR/rootfs.ext2" 2>/dev/null | sed -n 's/^Filesystem UUID: *\(.*\)/\1/p')
[ -n "$UUID" ] || { echo "post-image: não achei o UUID de rootfs.ext2" >&2; exit 1; }

mkdir -p "$BINARIES_DIR/efi-part/EFI/BOOT" "$BINARIES_DIR/ilrdos-boot"
sed "s/UUID_TMP/$UUID/g" "$HERE/grub.cfg" > "$BINARIES_DIR/efi-part/EFI/BOOT/grub.cfg"

cp "$HERE/ilrdos.txt.example"          "$BINARIES_DIR/ilrdos-boot/ilrdos.txt"
cp "$HERE/ilrdos-robot.txt.example"    "$BINARIES_DIR/ilrdos-boot/ilrdos-robot.txt"
cp "$HERE/ilrdos-iot.txt.example"      "$BINARIES_DIR/ilrdos-boot/ilrdos-iot.txt"
cp "$HERE/ilrdos-fleet.txt.example"    "$BINARIES_DIR/ilrdos-boot/ilrdos-fleet.txt"
cp "$HERE/ilrdos-facility.txt.example" "$BINARIES_DIR/ilrdos-boot/ilrdos-facility.txt"

sed "s/UUID_TMP/$UUID/g" "$HERE/genimage-efi.cfg" > "$BINARIES_DIR/genimage-efi.cfg"
support/scripts/genimage.sh -c "$BINARIES_DIR/genimage-efi.cfg"
