# Boot UEFI x86_64 de Lumos

## Statut

Lumos peut booter en **UEFI x86_64** via GRUB Multiboot2 et le framebuffer GOP. L’ISO UEFI et l’image USB UEFI sont testés sous **QEMU avec OVMF**, avec le GUI, le shell et la sortie série. Un test Secure Boot QEMU avec clé éphémère est également disponible.

**La tour physique n’a pas été validée.** L’image USB normale reste non signée ; la signature de production, l’enrollment d’une clé sur une tour et l’installation UEFI sur le disque interne restent des étapes séparées. Le guide actuel permet un test live, pas une installation UEFI complète sur la tour.

## Dépendances

Sur Debian/Ubuntu :

```sh
sudo apt install build-essential grub-pc-bin grub-common grub-efi-amd64-bin \
  xorriso mtools qemu-system-x86 ovmf openssl sbsigntool python3-virt-firmware python3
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

## Test Secure Boot QEMU

```sh
make test-secure-boot
```

Ce target utilise `scripts/test-secure-boot.py` et les fichiers OVMF Secure Boot. Il :

1. génère une clé RSA et un certificat dans un dossier temporaire, puis supprime la clé privée à la fin ;
2. signe une **copie** de `build/lumos-uefi-usb.img` avec `sbsign` ; l’image source n’est pas modifiée ;
3. enroll la clé publique dans PK, KEK et db d’une copie jetable des variables OVMF, puis active `SecureBootEnable` ;
4. boote QEMU en machine `q35` avec `OVMF_CODE_4M.secboot.fd` et vérifie que l’image signée atteint `GUI: OK` et `lumos> ` ;
5. vérifie que l’image originale non signée est refusée avec `Access Denied` et `No bootable option or device was found`.

Les disques QEMU utilisent `snapshot=on` : aucune image source ni aucun périphérique physique n’est écrit. Les variables OVMF sont des copies jetables. Les chemins peuvent être remplacés avec `SECURE_BOOT_CODE` et `SECURE_BOOT_VARS` dans le Makefile.

Le noyau reste un ELF Multiboot2 embarqué dans le GRUB standalone. La signature couvre donc le binaire `BOOTX64.EFI` complet, noyau et configuration compris, mais **ne fournit pas une signature indépendante du noyau**. La clé est uniquement destinée aux tests QEMU ; elle n’est ni commitée ni destinée à une tour de production.

## Utiliser l’image USB sur une tour UEFI

**Attention :** l’écriture de l’image efface la clé USB sélectionnée. Vérifie sa capacité et son identité. Ne sélectionne jamais le disque interne de la tour.

1. Utilise `build/lumos-uefi-usb.img`, pas `build/lumos-usb.img` qui est destiné au BIOS.
2. Avec Rufus ou balenaEtcher, choisis la clé amovible et, si proposé, le mode **image DD**.
3. Dans l’UEFI de la tour, choisis la clé comme périphérique de boot UEFI.
4. L’image USB normale est non signée : avec Secure Boot activé sur la tour, elle sera refusée. N’utilise pas l’image de test signée avec la clé éphémère sur une tour ; une signature de production et l’enrollment de la clé correspondante sont nécessaires.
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
- Secure Boot de test QEMU est validé avec une clé éphémère et GRUB standalone signé ; la signature de production, l’enrollment sur tour et la validation physique ne sont pas validés.
- Pas d’installateur UEFI sur le disque interne ni d’entrée NVRAM automatisée.
- Framebuffer GOP en 1024x768x32 ; pas de commutation dynamique de résolution.
- Clavier PS/2 et sortie série COM1 ; pas de clavier USB.
