# Étape 5 — persistance ATA et DiskFS

## Objectif

Le RAMFS de l’étape 3 perd ses fichiers à l’arrêt de la machine. Cette étape ajoute un petit système de fichiers persistants sur un disque ATA virtuel ou physique. Le noyau sait maintenant **lire un disque au boot**, mais il ne formate et n’écrit dessus que après une commande explicite.

Cette étape reste expérimentale. Elle ne transforme pas Lumos en distribution installable et ne prend pas en charge l’UEFI ou USB. Le chemin SATA/AHCI est ajouté dans [l’étape 6](step-06-bios-ahci.md), puis le backend NVMe dans [l’étape 8](step-08-nvme.md).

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

`ata_init` envoie la commande IDENTIFY et vérifie que le disque annonce la prise en charge du LBA. Les fonctions `ata_read_sector` et `ata_write_sector` attendent les états BSY/DRQ, transfèrent 256 mots de 16 bits, puis vérifient les erreurs. L’écriture envoie aussi CACHE FLUSH. Il n’y a pas encore de DMA, d’interruption ATA ou de gestion AHCI.

## Format DiskFS

DiskFS est volontairement petit pour tenir dans les allocateurs existants. Il utilise un superblock, une table de répertoire et des emplacements de données de taille fixe.

```text
LBA 0       superblock de 512 octets
            magic "LUMOSFS1", version, nombre de fichiers,
            nombre maximal de fichiers, début des données,
            nombre de secteurs par fichier
            checksum CRC32 et sequence pour choisir la métadonnée valide la plus récente

LBA 1       répertoire de 512 octets
            16 entrées de 32 octets

LBA 2       données du fichier 0, 4 secteurs = 2048 octets
LBA 6       données du fichier 1
...
LBA 62      données du fichier 15
LBA 66      copie de secours du superblock
LBA 67      copie de secours du répertoire
LBA 68      fin de la zone réservée DiskFS
```

Une entrée de répertoire contient :

```text
nom[12]          nom terminé par NUL, 11 caractères maximum
first_sector     premier secteur du fichier, en LBA absolu
sector_count     toujours 4
size             taille utile en octets, 2048 maximum
flags            1 si l’entrée est utilisée
reserved         CRC32 de l’entrée, ou zéro pour une ancienne image compatible
```

Le montage accepte un disque d’au moins 66 secteurs pour rester compatible avec les anciennes images. Le formatage exige 68 secteurs afin d’écrire les copies de secours aux LBA 66 et 67. Les tests utilisent une image RAW de 1 MiB.

Le superblock et chaque entrée utilisée portent un CRC32. Une sequence identifie la version des métadonnées. Au boot, DiskFS valide les copies principale et de secours et charge la version valide la plus récente. Si la copie principale est corrompue, la copie de secours peut être utilisée sans écrire sur le disque pendant le montage. Les anciennes entrées avec un checksum nul restent acceptées pour la compatibilité.

Le système reste à plat : pas de sous-répertoires ou de permissions. Les copies de métadonnées améliorent la récupération, mais les écritures de données ne sont pas journalisées ni atomiques.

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
format confirm             initialise DiskFS et vide le RAMFS
write hello.txt texte      crée ou remplace un fichier
cat hello.txt              affiche un fichier
rm hello.txt               supprime un fichier
ls                         liste les fichiers du RAMFS
```

`write` et `rm` mettent aussi le RAMFS à jour. Si DiskFS est actif, ils écrivent également les métadonnées et les données sur le disque. Sans disque formaté, `write` affiche clairement que le fichier est seulement en RAM.

Si un contrôleur NVMe était déjà actif au boot, Lumos ne le réinitialise pas automatiquement. Tapez `nvme reset confirm` pour autoriser cette réinitialisation et remonter DiskFS avec le backend NVMe. Cette commande ne formate pas le disque ; `format confirm` reste une opération distincte et destructive.

**Attention :** `format confirm` efface la table DiskFS et rend les anciennes données de la zone DiskFS inaccessibles. La commande exige le mot `confirm` pour éviter un formatage accidentel. Ne l’utilisez jamais sur un disque contenant des données que vous voulez conserver. Le formatage ne constitue pas un effacement sécurisé de tout le disque.

## Test QEMU rejouable

```sh
make test-persistence
```

Le script `scripts/test-persistence.py` :

1. crée une image RAW jetable de 1 MiB dans `build/` ;
2. démarre Lumos avec cette image en IDE primaire ;
3. exécute `format confirm`, puis `write hello.txt persisted-data` ;
4. arrête QEMU et redémarre avec la **même image** ;
5. vérifie que `cat hello.txt` retourne encore `persisted-data`.

Le test ne demande aucun accès à un disque de la machine hôte. `make test` exécute aussi ce scénario, en plus des tests graphique, texte, clavier et souris.

```sh
make test-recovery
```

Ce test corrompt ensuite le superblock principal de l’image, redémarre QEMU et vérifie que la copie de secours charge le répertoire et que `hello.txt` reste lisible. Le message attendu est `Metadata recovery after primary corruption: OK`.

Pour lancer manuellement le variant texte avec une image virtuelle :

```sh
truncate -s 1M build/lumos-data.img
qemu-system-x86_64 -cdrom build/lumos-text.iso \
  -drive file=build/lumos-data.img,format=raw,if=ide \
  -m 128M
```

Cette commande utilise uniquement le fichier `build/lumos-data.img`. Ne remplacez pas ce fichier par `/dev/sdX` ou une partition réelle avec ce noyau expérimental.

## Limites et prochaines étapes

- À cette étape, ATA PIO primaire master en LBA28 seulement ; AHCI est ajouté dans l’étape 6, tandis que NVMe et USB restent absents.
- 16 fichiers, noms de 11 caractères maximum, fichiers de 2048 octets maximum.
- Pas de répertoires, permissions, journal de données ou transactions crash-safe complètes ; seules les métadonnées ont CRC32 et copies de secours.
- Pas d’installation de Lumos sur le disque de boot ; DiskFS est une zone de données dédiée.
- Le matériel réel et l’UEFI restent à tester et à implémenter avant une installation sur tour.
