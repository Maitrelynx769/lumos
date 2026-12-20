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
```

Les fichiers produits sont :

```text
build/lumos-uefi.iso       ISO de boot UEFI avec GRUB et GOP
build/lumos-uefi-usb.img   image USB UEFI avec partition FAT32 EFI
```

L’image USB contient `/EFI/BOOT/BOOTX64.EFI`. `grub-mkstandalone` embarque le noyau et `boot/grub-uefi.cfg` dans ce binaire ; il n’est pas nécessaire de copier manuellement le noyau sur la clé.

## Tester dans QEMU

```sh
make test-uefi
make test-uefi-usb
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

## Ne pas confondre avec DiskFS

Le test live ne doit pas utiliser `format confirm`, `write` ou `rm` sur le disque interne. DiskFS reste réservé à un disque de données dédié et sauvegardé. L’installateur `scripts/install-bios.sh` est réservé au chemin BIOS ; il n’installe pas Lumos en UEFI.

## Limites

- Testé sous OVMF, pas sur le matériel physique de l’utilisateur.
- Secure Boot non pris en charge.
- Pas d’installateur UEFI sur le disque interne ni d’entrée NVRAM automatisée.
- Framebuffer GOP en 1024x768x32 ; pas de commutation dynamique de résolution.
- Clavier PS/2 et sortie série COM1 ; pas de clavier USB.
