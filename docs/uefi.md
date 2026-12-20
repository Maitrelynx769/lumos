# Boot UEFI x86_64 de Lumos

## Statut

Lumos peut booter en **UEFI x86_64** via GRUB Multiboot2 et le framebuffer GOP. L’ISO UEFI et l’image USB UEFI sont testés sous **QEMU avec OVMF**, avec le GUI, le shell et la sortie série.

**La tour physique n’a pas été validée.** Secure Boot, l’installation UEFI sur le disque interne et les pilotes propres au matériel restent des étapes séparées. Le guide actuel permet un test live, pas une installation UEFI complète sur la tour.

## Dépendances

Sur Debian/Ubuntu :

```sh
sudo apt install build-essential grub-pc-bin grub-common grub-efi-amd64-bin \
  xorriso mtools qemu-system-x86 ovmf python3
```

OVMF est nécessaire uniquement pour tester UEFI dans QEMU. Le chemin BIOS existant ne l’utilise pas.

## Construire les artefacts UEFI

```sh
make uefi
make uefi-usb
make install-uefi-media
```

Les fichiers produits sont :

```text
build/lumos-uefi.iso              ISO de boot UEFI avec GRUB et GOP
build/lumos-uefi-usb.img          image USB UEFI avec partition FAT32 EFI
build/lumos-uefi-installed.img    copie de l’image USB sur une image RAW jetable
```

L’image USB contient `/EFI/BOOT/BOOTX64.EFI`. `grub-mkstandalone` embarque le noyau et `boot/grub-uefi.cfg` dans ce binaire ; il n’est pas nécessaire de copier manuellement le noyau sur la clé.

## Tester dans QEMU

```sh
make test-uefi
make test-uefi-usb
make test-install-uefi-media
```

Pour lancer une session interactive :

```sh
make run-uefi
```

Si OVMF est installé à un autre emplacement, utilise le firmware combiné :

```sh
make run-uefi OVMF=/chemin/vers/OVMF.fd
```

Si ta distribution fournit `OVMF_CODE_4M.fd` et `OVMF_VARS_4M.fd` séparés, le Makefile les détecte automatiquement et utilise pflash. Les tests copient le store de variables pour ne pas modifier celui de l’hôte.

Les tests vérifient le boot Multiboot2, le framebuffer `1024x768x32`, le GUI, le scheduler, le RAMFS et le prompt du shell. Aucun disque physique n’est accédé.

## Utiliser l’image USB sur une tour UEFI

**Attention :** l’écriture de l’image efface la clé USB sélectionnée. Vérifie sa capacité et son identité. Ne sélectionne jamais le disque interne de la tour.

1. Utilise `build/lumos-uefi-usb.img`, pas `build/lumos-usb.img` qui est destiné au BIOS.
2. Avec Rufus ou balenaEtcher, choisis la clé amovible et, si proposé, le mode **image DD**.
3. Dans l’UEFI de la tour, choisis la clé comme périphérique de boot UEFI.
4. Secure Boot n’est pas pris en charge par le binaire non signé fourni ici ; ne le modifie pas sans sauvegarde et sans comprendre les conséquences.
5. Au boot, vérifie `Framebuffer: 1024x768x32`, `GUI: OK` et le prompt `lumos>`.

Le clavier PS/2 est recommandé. Le clavier USB, le réseau UEFI et l’installation sur le disque interne ne sont pas implémentés.

## Copier l’image UEFI

Pour tester sans périphérique physique, copie l’image USB sur un fichier RAW jetable :

```sh
make install-uefi-media
# ou manuellement :
./scripts/install-uefi-usb.sh build/lumos-uefi-usb.img build/lumos-uefi-installed.img
```

Pour écrire sur une **clé USB amovible**, identifie d’abord le disque avec `lsblk`, fais une sauvegarde et démonte ses partitions. La commande suivante efface entièrement le périphérique indiqué :

```sh
sudo ./scripts/install-uefi-usb.sh --device /dev/sdX \
  --yes-I-UNDERSTAND-DESTRUCTIVE build/lumos-uefi-usb.img
```

Remplace `/dev/sdX` par le disque entier, jamais par une partition et jamais par le disque interne de la tour. Le script refuse les partitions et les périphériques montés lorsqu’`lsblk` ou `findmnt` est disponible, mais cette vérification ne remplace pas ton contrôle. Cette opération crée une clé **live UEFI** ; elle n’installe pas Lumos sur le disque interne.

## Ne pas confondre avec DiskFS

Le test live ne doit pas utiliser `format confirm`, `write` ou `rm` sur le disque interne. DiskFS reste réservé à un disque de données dédié et sauvegardé. L’installateur `scripts/install-bios.sh` est réservé au chemin BIOS ; il n’installe pas Lumos en UEFI.

## Limites

- Testé sous OVMF, pas sur le matériel physique de l’utilisateur.
- Secure Boot non pris en charge.
- Pas d’installateur UEFI sur le disque interne ni d’entrée NVRAM automatisée.
- Framebuffer GOP en 1024x768x32 ; pas de commutation dynamique de résolution.
- Clavier PS/2 et sortie série COM1 ; pas de clavier USB.
