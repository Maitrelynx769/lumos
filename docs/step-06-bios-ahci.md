# Étape 6 — chemin BIOS Legacy et SATA/AHCI

## Objectif et périmètre

Cette étape prépare le chemin matériel demandé pour une tour ancien PC : **BIOS Legacy/CSM avec un contrôleur SATA/AHCI**. Elle ajoute la detection PCI, l’activation du bus mastering et un driver AHCI utilisé par DiskFS.

Le résultat validé est un **test live et une installation BIOS sur image dans QEMU**. L’installateur copie l’ISO hybride sur une image ou, avec une confirmation destructive explicite, sur un disque dédié. Le noyau n’a pas été testé sur le matériel physique de l’utilisateur.

## Detection PCI

Le driver utilise le mécanisme de configuration PCI n°1 :

```text
outl(0xCF8, adresse_bus_slot_fonction_registre)
inl(0xCFC, valeur_32_bits)
```

Il recherche un périphérique dont les codes sont :

```text
classe      0x01 : stockage de masse
subclasse   0x06 : SATA
prog-if     0x01 : AHCI 1.0
```

Pour le contrôleur trouvé, le driver active les bits **Memory Space** et **Bus Master** du registre PCI Command. Il lit ensuite ABAR (BAR5), l’adresse des registres mémoire du contrôleur AHCI. La version actuelle accepte un ABAR situé dans les 4 premiers GiB, couvert par la map identité du noyau.

## Port AHCI et DMA

Un seul port et un seul disque sont utilisés à la fois. Les structures DMA sont statiques, alignées et placées dans le noyau :

```text
command list : 32 entêtes de 32 octets, alignement 1 Kio
received FIS : 256 octets, alignement 256 octets
command table: FIS de commande + une entrée PRDT
data buffer  : 512 octets, alignement 128 octets
```

Ces adresses sont inférieures à 4 GiB et déjà accessibles par la pagination identité. Le driver arrête proprement le port avant de remplacer sa liste de commandes, programme CLB/FB, vide les statuts d’erreur et utilise l’interrogation (`polling`) plutôt que les interruptions AHCI.

```text
PCI AHCI
   |
   | registres MMIO ABAR
   v
port SATA ---- command list ---- command table ---- PRDT ---- buffer 512 octets
   |                                                           |
   +---------------------- disque SATA -------------------------+
```

## Commandes ATA transportées par AHCI

Le driver utilise les FIS ATA suivantes :

- `IDENTIFY` (`0xEC`) pour lire les capacités et le nombre de secteurs ;
- `READ DMA EXT` (`0x25`) pour lire un secteur ;
- `WRITE DMA EXT` (`0x35`) pour écrire un secteur ;
- `FLUSH CACHE EXT` (`0xEA`) après chaque écriture.

Chaque commande a un timeout. Les erreurs `TFES`, les erreurs ATA et les états BSY/DRQ sont vérifiés. Les écritures ne sont jamais envoyées pendant l’initialisation : le boot fait IDENTIFY et des lectures pour monter DiskFS.

## Couche de blocs commune

`drivers/block.c` choisit AHCI en premier, puis retombe sur l’ATA PIO historique si aucun disque AHCI exploitable n’est trouvé. DiskFS ne dépend plus directement d’un backend :

```text
DiskFS
  |
  v
block_read_sector / block_write_sector
  |
  +-- ahci_*  : SATA/AHCI
  +-- ata_*  : ATA PIO primaire master
```

La sortie série et VGA indiquent le backend, par exemple `Block backend: ahci` ou `Block backend: ata-pio`.

## Test QEMU AHCI

```sh
make test-ahci
```

Le test réutilise `scripts/test-persistence.py` avec ces périphériques QEMU :

```text
-device ich9-ahci,id=lumos_ahci
-drive if=none,id=lumos_disk,file=<image-jetable>,format=raw
-device ide-hd,drive=lumos_disk,bus=lumos_ahci.0
```

Il exécute le même scénario que le test ATA : image RAW de 1 MiB, `format confirm`, écriture d’un fichier, arrêt et second boot avec la même image, puis relecture. Le message de réussite est :

```text
AHCI disk persistence across reboot: OK
```

`make test` exécute également ce test. Aucun disque physique n’est accédé par les tests.

## Checklist pour un test live sur tour

1. Sauvegarder les données du disque SATA avant toute commande de formatage.
2. Identifier exactement le disque et le périphérique USB/CD dans le BIOS ou avec `lsblk` depuis un autre système.
3. Configurer le BIOS en **Legacy/CSM** et choisir le CD/USB comme périphérique de boot.
4. Démarrer l’ISO Lumos et vérifier visuellement `Block backend: ahci`.
5. Ne pas exécuter `format confirm` sur le disque de boot ou sur un disque contenant des données à conserver.
6. Noter le modèle du processeur, de la carte mère, du contrôleur SATA, de la carte graphique et la quantité de RAM pour les tests suivants.

L’ISO GRUB produit par le Makefile est une image hybride BIOS. Les commandes `make usb` et `make install-image` produisent respectivement `build/lumos-usb.img` et `build/lumos-install.img`, sans écrire sur aucun périphérique. `make test-install` vérifie le boot de cette image comme disque BIOS dans QEMU. La procédure complète, y compris le mode destructif protégé pour un disque dédié, se trouve dans [l’installateur BIOS](install-bios.md).

## Limites restantes pour une installation physique

- L’installateur est testé sur images QEMU, mais pas sur le matériel réel ; la validation QEMU ne garantit pas la compatibilité de la tour.
- L’installateur copie l’ISO hybride ; il ne configure pas l’UEFI et ne gère pas les mises à jour du firmware.
- Un seul port AHCI et un seul disque sont gérés ; pas de NCQ ni de multiplicateur de ports.
- ABAR/BAR doit être dans les 4 premiers GiB ; les adresses MMIO hautes ne sont pas encore mappées.
- Le boot UEFI est documenté dans [le guide UEFI](uefi.md), mais l’installateur UEFI sur disque interne, les formats NVMe autres que 512/4 Kio et USB mass storage restent absents. L’USB HID UHCI prend en charge les ports racine et les hubs énumérés synchrone au boot, sans hotplug ; voir [le framework de drivers](driver-framework.md).
- La RAM est limitée à 64 GiB par l’allocateur et les mappings ; SMP et APIC restent absents.
- DiskFS v2 utilise deux slots, des métadonnées redondantes et un journal de métadonnées pour protéger les écritures contre une coupure, mais ne journalise pas les contenus des fichiers.

La prochaine étape est une validation live puis une installation sur la tour avec sauvegarde et confirmation explicite du périphérique cible.
