# Étape 5 — persistance ATA et DiskFS

## Objectif

Le RAMFS de l’étape 3 perd ses fichiers à l’arrêt de la machine. Cette étape ajoute un petit système de fichiers persistants sur un disque ATA virtuel ou physique. Le noyau **lit un disque au boot**, mais ne formate et n’écrit dessus que après une commande explicite.

DiskFS v2 legacy et DiskFS v3 sont testés dans QEMU avec ATA PIO, AHCI et NVMe. Le boot UEFI est traité dans [le guide UEFI](uefi.md) ; DiskFS ne prend pas en charge USB mass storage. Les chemins SATA/AHCI et NVMe sont décrits dans [l’étape 6](step-06-bios-ahci.md) et [l’étape 8](step-08-nvme.md). L’installation BIOS du système est documentée séparément dans [l’installateur](install-bios.md).

`format confirm` initialise toujours le format v2 legacy pour préserver les images et tests existants. `format v3 confirm` active explicitement le format arborescent avec permissions. Les deux commandes sont destructives et exigent le mot `confirm`.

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

## Format DiskFS v3 arborescent

DiskFS v3 stocke jusqu’à 16 fichiers et 16 dossiers, hors racine. Chaque entrée de 192 octets contient un chemin canonique de 128 octets maximum, un nom de 32 octets maximum, le slot de données, le type, la taille, owner/group/mode, les flags et un CRC32. Les chemins canoniques font au maximum 127 caractères et les noms 31 caractères.

```text
LBA 0       superblock principal
LBA 1–12    répertoire principal : 32 entrées de 192 octets
LBA 13      superblock de secours
LBA 14–25   répertoire de secours
LBA 26–89   slots de données principaux : 16 fichiers × 4 secteurs
LBA 90–153  slots de données secondaires : 16 fichiers × 4 secteurs
LBA 154–167 journal slot 0 : en-tête, superblock et répertoire
LBA 168–181 journal slot 1 : en-tête, superblock et répertoire
LBA 182     fin de la zone DiskFS v3 (exclusive)
```

Une image v3 exige donc **182 secteurs de 512 octets**, soit 93 184 octets. Les tests utilisent une image RAW jetable de 1 MiB. Le superblock et chaque entrée utilisée portent des CRC32 ; le superblock contient aussi la sequence, le CRC32 du répertoire et le mode de la racine.

Au montage, DiskFS valide les copies principale, de secours et de journal, y compris si le superblock principal est corrompu. Il charge en RAM la version valide la plus récente et importe l’arborescence, les fichiers et leurs owner/group/mode dans le RAMFS. Le boot ne fait que des lectures et ne réécrit pas le journal pendant le replay.

## Format DiskFS v2 legacy

DiskFS v2 reste à plat : 16 fichiers racine, noms de 11 caractères maximum et fichiers de 2048 octets maximum. Il ne stocke ni dossiers, ni chemins imbriqués, ni owner/group/mode. Seuls les fichiers racine sont synchronisés avec `write` et `rm` ; les fichiers dans un sous-dossier RAMFS restent volatils.

```text
LBA 0       superblock principal de 512 octets
LBA 1       répertoire principal : 16 entrées de 32 octets
LBA 2–65    slots de données principaux : 16 fichiers × 4 secteurs
LBA 66      copie de secours du superblock
LBA 67      copie de secours du répertoire
LBA 68–131  slots de données secondaires : 16 fichiers × 4 secteurs
LBA 132–137 deux slots de journal de trois secteurs chacun
LBA 138     fin de la zone journalisée DiskFS v2 (exclusive)
```

Le nouveau `format confirm` exige **138 secteurs**. Les images v2 existantes sans journal restent lisibles et utilisent le chemin legacy ; les anciennes images v1 restent lisibles en lecture seule.

## Transactions et journal

Pour remplacer un fichier, DiskFS n’écrit pas directement par-dessus l’ancien slot :

```text
1. écrire le nouveau contenu dans l’autre slot
2. incrémenter la sequence et recalculer les CRC32
3. choisir le slot de journal le plus ancien
4. écrire l’en-tête non commité et les métadonnées du journal
5. écrire l’en-tête commité : point de durabilité de la transaction
6. mettre à jour au mieux les copies de secours puis principales
```

Si la machine s’arrête avant le marqueur commité, l’ancien état reste utilisable. Après le marqueur commité, le montage rejoue la nouvelle métadonnée en RAM même si les copies principale et secours sont restées à l’ancienne version. `fsck repair confirm` peut ensuite synchroniser explicitement les copies de métadonnées.

Cette protection suppose des écritures de secteurs atomiques de la part du backend. Le journal porte sur les **métadonnées** ; les contenus utilisent deux slots de données et ne sont pas journalisés individuellement. Les slots de données n’ont pas de checksum propre.

## Commandes du shell

```text
nvme reset confirm         réinitialise un contrôleur NVMe actif et remonte DiskFS
fsck                       vérifie les métadonnées DiskFS sans écrire
fsck repair confirm        répare les métadonnées comme root, après confirmation
format confirm             initialise DiskFS v2 legacy journalisé et vide le RAMFS
format v3 confirm          initialise DiskFS v3 arborescent et vide le RAMFS
write /chemin texte        crée ou remplace un fichier
cat /chemin                affiche un fichier
mkdir /dossier             crée un dossier
rmdir /dossier             supprime un dossier vide
chmod /chemin mode         change le mode octal comme root ou owner
rm /chemin                 supprime un fichier
ls [-l] [chemin]           liste les fichiers et dossiers
```

`write` et `rm` mettent aussi le RAMFS à jour. Avec DiskFS v2 actif, seuls les fichiers racine sont synchronisés. Avec DiskFS v3 actif, les chemins canoniques des dossiers et fichiers imbriqués, leurs types et leurs permissions sont synchronisés. Sans disque formaté, les modifications restent en RAM et le shell l’indique clairement. Sur une ancienne image v1, le disque est en lecture seule.

`fsck` vérifie les CRC32, les sequences, les copies principale/secours et la cohérence des journals sans modifier le disque. `fsck repair confirm` est réservé à root et copie le plus récent état valide vers les copies principale et secours ; il ne réécrit pas les slots de données. La réparation doit être suivie d’un redémarrage pour revérifier le montage.

Si un contrôleur NVMe était déjà actif au boot, tapez `nvme reset confirm` pour autoriser sa réinitialisation et remonter DiskFS avec le backend NVMe. Cette commande ne formate pas le disque.

**Attention :** `format confirm` et `format v3 confirm` effacent la table DiskFS et rendent les anciennes données de la zone DiskFS inaccessibles. Ne les utilisez jamais sur un disque contenant des données à conserver. Le formatage ne constitue pas un effacement sécurisé de tout le disque.

## Tests QEMU rejouables

```sh
make test-persistence
make test-recovery
make test-atomic
make test-journal
make test-fsck
make test-v3
make test-v3-journal
```

Le script `scripts/test-persistence.py` couvre les modes `v2`, `v3` et `v3journal` avec des images RAW jetables :

1. crée une image dans `build/` et démarre Lumos avec cette image ;
2. exécute `format confirm` ou `format v3 confirm` ;
3. crée des dossiers, écrit des fichiers et change leurs permissions ;
4. arrête QEMU puis redémarre avec la **même image** ;
5. vérifie la persistance, les chemins relatifs/absolus, owner/group/mode, la coupure avant commit, le replay et la réparation.

Les variants v2 couvrent ATA, AHCI, NVMe et NVMe 4 Kio. Les variants v3 couvrent ATA, AHCI, NVMe et NVMe 4 Kio pour la persistance, puis ATA et NVMe 4 Kio pour la coupure/replay. `make test` exécute ces targets.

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
- DiskFS v2 est limité à 16 fichiers racine de 2048 octets et 11 caractères de nom. DiskFS v3 est limité à 16 fichiers et 16 dossiers, fichiers de 2048 octets, chemins de 127 caractères et noms de 31 caractères.
- Ni v2 ni v3 ne gère de liens symboliques. Leur journal porte sur les métadonnées, pas sur un journal complet des données.
- DiskFS v3 persiste l’arborescence et les UID/GID/mode, mais pas la base des comptes et mots de passe, qui reste en mémoire. Les comptes de production et la persistance des comptes restent à faire.
- DiskFS reste une zone de données dédiée ; l’installation du système sur le disque de boot est traitée dans [l’installateur BIOS](install-bios.md).
- Le matériel réel, Secure Boot de production et l’installation UEFI interne restent à valider et à implémenter avant une installation sur tour.
