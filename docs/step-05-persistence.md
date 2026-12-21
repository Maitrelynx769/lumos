# Étape 5 — persistance ATA et DiskFS

## Objectif

Le RAMFS de l’étape 3 perd ses fichiers à l’arrêt de la machine. Cette étape ajoute un petit système de fichiers persistants sur un disque ATA virtuel ou physique. Le noyau **lit un disque au boot**, mais ne formate et n’écrit dessus que après une commande explicite.

DiskFS v2 est testé dans QEMU avec ATA PIO, AHCI et NVMe. Le boot UEFI est traité dans [le guide UEFI](uefi.md) ; DiskFS ne prend pas en charge USB mass storage. Les chemins SATA/AHCI et NVMe sont décrits dans [l’étape 6](step-06-bios-ahci.md) et [l’étape 8](step-08-nvme.md). L’installation BIOS du système est documentée séparément dans [l’installateur](install-bios.md).

## ATA PIO, secteurs et LBA

Un disque dur organise ses données en blocs de 512 octets appelés **secteurs**. En mode LBA28, un secteur est désigné par un numéro linéaire de 28 bits. Le driver `drivers/ata.c` utilise le bus IDE primaire, disque master, et le transfert **PIO** : le CPU lit ou écrit les mots de données dans le port `0x1F0`.

```text
CPU
 |
 | ports d'E/S 0x1F0–0x1F7
 v
contrôleur ATA PIO ---- disque
                       |
                       +-- IDENTIFY : capacités et nombre de secteurs
                       +-- lecture LBA28 : 512 octets
                       +-- écriture LBA28 : 512 octets
                       +-- CACHE FLUSH : validation de l’écriture
```

`ata_init` envoie la commande IDENTIFY et vérifie que le disque annonce la prise en charge du LBA. Les fonctions `ata_read_sector` et `ata_write_sector` attendent les états BSY/DRQ, transfèrent 256 mots de 16 bits, puis vérifient les erreurs. L’écriture envoie aussi CACHE FLUSH. Il n’y a pas encore de DMA, d’interruption ATA ou de gestion AHCI dans ce driver.

## Format DiskFS v2

DiskFS est volontairement petit pour tenir dans les allocateurs existants. Il utilise un superblock, une table de répertoire et **deux emplacements de données** par fichier.

```text
LBA 0       superblock principal de 512 octets
            magic "LUMOSFS1", version 2, nombre de fichiers,
            nombre maximal de fichiers, début des données,
            nombre de secteurs par fichier
            CRC32 du superblock, sequence et CRC32 du répertoire

LBA 1       répertoire principal de 512 octets
            16 entrées de 32 octets

LBA 2       slot principal du fichier 0, 4 secteurs = 2048 octets
LBA 6       slot principal du fichier 1
...
LBA 62      slot principal du fichier 15
LBA 66      copie de secours du superblock
LBA 67      copie de secours du répertoire
LBA 68      slot secondaire du fichier 0, 4 secteurs
LBA 72      slot secondaire du fichier 1
...
LBA 128     slot secondaire du fichier 15
LBA 132     fin de la zone réservée DiskFS v2 (exclusive)
```

Une entrée de répertoire contient :

```text
nom[12]          nom terminé par NUL, 11 caractères maximum
first_sector     premier secteur du slot actif, en LBA absolu
sector_count     toujours 4
size             taille utile en octets, 2048 maximum
flags            bit 0 : entrée utilisée ; bit 31 : slot secondaire
reserved         CRC32 de l’entrée, obligatoire en version 2
```

Le montage accepte les anciennes images v1 d’au moins 66 secteurs pour rester compatible en lecture seule. Le formatage v2 exige **132 secteurs** afin d’écrire les deux slots et les copies de secours. Les tests utilisent une image RAW de 1 MiB.

Le superblock v2 et chaque entrée utilisée portent des CRC32. Le superblock contient aussi le CRC32 du répertoire et une sequence. Au boot, DiskFS valide ensemble le superblock, le répertoire et les entrées, puis charge la version valide la plus récente. Si la copie principale est corrompue, la copie de secours peut être utilisée sans écrire sur le disque pendant le montage. Les anciennes entrées avec un checksum nul restent acceptées pour la compatibilité v1, mais ces images ne sont pas modifiables.

## Transaction d’écriture

Pour remplacer un fichier, DiskFS n’écrit pas directement par-dessus l’ancien slot :

```text
1. écrire le nouveau contenu dans l’autre slot
2. incrémenter la sequence et recalculer les CRC32
3. écrire répertoire puis superblock de secours
4. écrire répertoire puis superblock principal
5. seulement après cette commit, le nouveau slot devient actif
```

Si la machine s’arrête avant l’étape 5, les anciennes métadonnées désignent encore l’ancien slot intact. Si la commit aboutit, les métadonnées désignent le nouveau slot complet. Les copies principale et secours sont validées ensemble au prochain montage. Cette protection suppose des écritures de secteurs atomiques de la part du backend ; elle ne remplace pas un journal applicatif complet ni une sauvegarde.

## Montage au boot

L’ordre dans `kernel/main.c` est :

```text
RAMFS initial + auto-test
        |
        v
block_init + lecture des copies de métadonnées
        |
        +-- disque absent ou non formaté : conserver le RAMFS initial
        +-- DiskFS valide : charger ses fichiers dans le RAMFS
        +-- erreur : afficher un diagnostic et proposer format confirm
```

Le boot ne fait que des **lectures**. Il ne formate jamais un disque automatiquement. Si un DiskFS valide est présent, ses fichiers remplacent les fichiers initiaux du RAMFS ; sinon `hello.txt`, `readme.txt` et `motd.txt` restent disponibles.

## Commandes du shell

```text
nvme reset confirm         réinitialise un contrôleur NVMe actif et remonte DiskFS
format confirm             initialise DiskFS v2 et vide le RAMFS
write hello.txt texte      crée ou remplace un fichier
cat hello.txt              affiche un fichier
rm hello.txt               supprime un fichier
ls                         liste les fichiers du RAMFS
```

`write` et `rm` mettent aussi le RAMFS à jour. Si DiskFS v2 est actif, ils écrivent également les données et les métadonnées sur le disque **uniquement pour les fichiers racine**. DiskFS v2 étant à plat, un fichier dans un sous-dossier RAMFS reste RAM-only et le shell l’indique explicitement. Sans disque formaté, `write` affiche clairement que le fichier est seulement en RAM. Sur une ancienne image v1, le shell indique que le disque est en lecture seule.

Si un contrôleur NVMe était déjà actif au boot, Lumos ne le réinitialise pas automatiquement. Tapez `nvme reset confirm` pour autoriser cette réinitialisation et remonter DiskFS avec le backend NVMe. Cette commande ne formate pas le disque ; `format confirm` reste une opération distincte et destructive.

**Attention :** `format confirm` efface la table DiskFS et rend les anciennes données de la zone DiskFS inaccessibles. La commande exige le mot `confirm` pour éviter un formatage accidentel. Ne l’utilisez jamais sur un disque contenant des données que vous voulez conserver. Le formatage ne constitue pas un effacement sécurisé de tout le disque.

## Tests QEMU rejouables

```sh
make test-persistence
make test-recovery
make test-atomic
```

Le script `scripts/test-persistence.py` :

1. crée une image RAW jetable de 1 MiB dans `build/` ;
2. démarre Lumos avec cette image en IDE primaire ;
3. exécute `format confirm`, crée `/nested`, écrit `/nested/volatile.txt` puis `write /hello.txt persisted-data` ;
4. arrête QEMU et redémarre avec la **même image** ;
5. vérifie que `cat hello.txt` retourne encore `persisted-data` et que `/nested/volatile.txt` est absent, car les dossiers et fichiers imbriqués sont volatils.

`make test-recovery` corrompt le superblock principal et vérifie la récupération depuis la copie de secours. `make test-atomic` écrit une seconde version dans l’autre slot, vérifie sa persistance, restaure les anciennes métadonnées et corrompt le nouveau slot pour simuler une coupure avant commit. Le montage doit alors recharger l’ancienne donnée, jamais le contenu partiel.

Ces tests ne demandent aucun accès à un disque de la machine hôte. Les variants AHCI et NVMe sont également exécutés par `make test`.

Pour lancer manuellement le variant texte avec une image virtuelle :

```sh
truncate -s 1M build/lumos-data.img
qemu-system-x86_64 -cdrom build/lumos-text.iso \
  -drive file=build/lumos-data.img,format=raw,if=ide \
  -m 128M
```

Cette commande utilise uniquement le fichier `build/lumos-data.img`. Ne remplacez pas ce fichier par `/dev/sdX` ou une partition réelle pour ce test.

## Limites et prochaines étapes

- ATA PIO primaire master en LBA28 ; AHCI et NVMe sont ajoutés dans les étapes suivantes.
- 16 fichiers, noms de 11 caractères maximum, fichiers de 2048 octets maximum.
- DiskFS v2 ne gère pas de répertoires, liens ou journal applicatif complet. Le RAMFS est arborescent mais volatil ; ses permissions et son arborescence ne sont pas persistées par DiskFS v2, qui ne stocke pas owner/group/mode.
- DiskFS v2 est une zone de données dédiée ; l’installation du système sur le disque de boot est traitée dans [l’installateur BIOS](install-bios.md).
- Le matériel réel et l’UEFI restent à valider et à implémenter avant une installation sur tour.
