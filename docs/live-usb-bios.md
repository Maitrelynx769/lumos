# Test live Lumos sur une tour BIOS

## Ce que ce livrable fait

`make usb` crée `build/lumos-usb.img`, une copie de l’ISO hybride BIOS `build/lumos.iso`. Ce fichier peut être écrit sur une **clé USB** pour tester Lumos sans installer de système sur le disque SATA.

Le boot du noyau ne fait que des lectures disque. Il ne formate pas le disque ; l’installation du chargeur BIOS est une opération distincte effectuée par le script hôte documenté dans [l’installateur](install-bios.md). Les commandes `write`, `rm` et `format confirm` ne doivent pas être utilisées sur un disque physique pendant ce test, sauf si tu as explicitement identifié un disque de données dédié et sauvegardé.

## 1. Produire l’image

Sur Debian/Ubuntu ou WSL :

```sh
make usb
```

Les fichiers produits sont :

```text
build/lumos.iso       ISO CD/DVD bootable BIOS
build/lumos-usb.img   image brute pour clé USB
```

Tu peux aussi télécharger l’artefact GitHub `lumos-usb` produit par la CI de la PR, si le workflow est terminé.

Vérification locale facultative :

```sh
make test-usb
```

Ce test démarre l’image comme disque dur BIOS dans QEMU. Il ne teste pas une clé USB physique.

## 2. Écrire l’image sur une clé USB

**Attention :** cette opération efface la clé USB sélectionnée. Vérifie sa capacité et son identité avant de continuer. Ne sélectionne jamais le disque SATA de la tour.

### Windows

1. Ouvre Rufus ou balenaEtcher.
2. Sélectionne `lumos-usb.img` (ou `lumos.iso` avec Rufus).
3. Dans Rufus, choisis le mode **image DD** si le logiciel le propose.
4. Sélectionne uniquement la lettre de la clé USB amovible, après avoir vérifié sa capacité.
5. Confirme l’effacement et attends la fin de l’écriture.

### Linux ou macOS

Utilise balenaEtcher ou un imager équivalent en sélectionnant l’image et la clé amovible. Si tu utilises `dd` manuellement, identifie d’abord le périphérique avec `lsblk` sous Linux ou `diskutil list` sous macOS ; ne copie pas une commande générique avec `/dev/sdX` sans avoir remplacé et revérifié la cible exacte.

## 3. Régler le BIOS de la tour

1. Sauvegarde les données importantes du disque SATA.
2. Ouvre le BIOS/UEFI setup.
3. Active **Legacy/CSM** et désactive le boot UEFI uniquement si nécessaire pour ce test.
4. Laisse le contrôleur SATA en **AHCI**.
5. Place la clé USB/CD avant le disque dur dans l’ordre de boot.
6. Sauvegarde et redémarre.

## 4. Vérifier le boot live

Au démarrage, la sortie VGA doit montrer le backend disque, par exemple :

```text
Block backend: ahci
```

Puis le shell `lumos>` doit apparaître. Tu peux utiliser `help`, `ls` et `cat hello.txt`.

- Si le backend est `none`, arrête le test et note le modèle du contrôleur SATA et de la carte mère. Ne forme pas le disque.
- Si le clavier ne répond pas, essaie un clavier **PS/2**. L’USB HID UHCI prend en charge les ports racine et les hubs énumérés au boot, mais pas le hotplug.
- Si le framebuffer ne s’initialise pas, utilise l’ISO texte `build/lumos-text.iso` pour le diagnostic.

## 5. Quitter sans modifier le disque

Ne lance pas `format confirm`. Pour un simple test live, évite aussi `write` et `rm` sur un disque physique : si un ancien DiskFS valide est présent, ces commandes peuvent modifier ses données.

Éteins la tour, retire la clé USB et redémarre sur le disque existant. L’installation de Lumos sur le disque SATA est une opération séparée, documentée dans [l’installateur BIOS](install-bios.md), avec sauvegarde et confirmation explicite du périphérique cible.

## Limites à connaître

- Test matériel réel pas encore effectué par le développement dans le sandbox.
- Un seul port AHCI et un seul disque sont pris en charge.
- ABAR doit être dans les 4 premiers GiB.
- Pas de formats NVMe autres que 512/4 Kio, USB mass storage, SMP ou APIC. L’USB HID est limité à UHCI et à l’énumération synchrone des hubs ; pour l’UEFI, voir [le guide UEFI](uefi.md).
- DiskFS v2 utilise des slots redondants, mais il ne faut pas l’utiliser sur le disque système sans sauvegarde et sans avoir validé le backend matériel.

Voir aussi [le chemin technique BIOS/AHCI](step-06-bios-ahci.md).
