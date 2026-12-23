# Systèmes de fichiers de Lumos

## RAMFS

`ramfs.c` fournit un système de fichiers arborescent en RAM avec jusqu’à 16 fichiers et 16 dossiers, hors racine. Les noms sont limités à 31 caractères et les chemins canoniques à 127 caractères. Les contenus sont alloués dans le heap du noyau ; sans image DiskFS v3, les dossiers et leurs métadonnées sont perdus au redémarrage.

L’API permet de créer, lire, lister, modifier et supprimer des fichiers, de créer et supprimer des dossiers vides, et de changer de répertoire courant. Les chemins absolus (`/projects/demo/note.txt`) et relatifs (`note.txt`, `demo/note.txt`, `../readme.txt`) sont acceptés, avec normalisation de `.`, `..`, des slashes répétés et du slash final. Le shell propose `mkdir`, `cd`, `pwd`, `rmdir` et `ls [-l] [chemin]`. `rmdir` refuse les dossiers non vides, la racine et le répertoire courant.

La racine appartient à `root:users` avec le mode `0775`, ce qui permet aux membres du groupe `users` comme alice de créer des fichiers racine tout en refusant la création à guest. Les nouveaux dossiers appartiennent à l’utilisateur courant avec le mode `0755` ; les nouveaux fichiers avec le mode `0644`. Les fichiers initiaux sont root `0444`. Les permissions owner/group/other `rwx` sont appliquées avec `accounts_check_permission` et peuvent être persistées par DiskFS v3 :

- la lecture d’un fichier et son contenu nécessitent le bit de lecture du fichier et l’exécution de chaque dossier traversé ;
- l’écriture d’un fichier existant nécessite son bit d’écriture ; la création exige l’écriture et l’exécution du dossier parent ;
- le listage d’un dossier exige sa lecture ; `cd` exige son bit d’exécution ;
- la suppression d’un fichier exige son bit d’écriture ainsi que l’écriture et l’exécution du dossier parent ; `rmdir` exige ces permissions sur le parent et un dossier vide.

`chmod` est réservé à root ou au owner des fichiers et dossiers. `ls -l` affiche mode/UID/GID et ne divulgue pas le contenu d’un fichier sans permission de lecture. Les comptes ne sont pas persistants ; sans DiskFS v3, les permissions le sont pas non plus.

DiskFS v2 reste à plat : il importe ses fichiers à la racine avec owner root `0644` et ne synchronise que les fichiers racine. DiskFS v3, activé avec `format v3 confirm`, stocke au contraire l’arborescence et les owner/group/mode des dossiers et fichiers imbriqués, puis les restaure au montage. Voir [les concepts de l’étape 3](../docs/step-03-shell.md) pour l’historique du RAMFS.

## DiskFS

`diskfs.c` ajoute une persistance testée sous QEMU via la couche de blocs, qui prend en charge ATA PIO primaire master, un port SATA/AHCI et NVMe avec jusqu’à 16 namespaces énumérés, un sélectionné à la fois, avec secteurs natifs de 512 octets ou 4 Kio émulés en secteurs de 512 octets. Au boot, le noyau lit le superblock et le répertoire ; si DiskFS est valide, ses fichiers sont chargés dans le RAMFS. Sans disque formaté, le RAMFS initial reste disponible et aucune écriture disque n’a lieu.

Le format v2 utilise un superblock au LBA 0, 16 entrées de répertoire au LBA 1, deux slots de quatre secteurs par fichier et des copies de secours aux LBA 66/67. Les nouvelles images journalisées exigent 138 secteurs : les LBA 132–137 contiennent deux slots de journal, chacun avec un en-tête CRC32/sequence/commit et les copies du superblock et du répertoire. Les images v2 existantes sans journal restent lisibles et conservent le chemin legacy ; les anciennes images v1 restent lisibles en lecture seule. Les noms sont limités à 11 caractères et les fichiers à 2048 octets.

Au boot, DiskFS choisit en RAM la version valide la plus récente parmi les copies principale, de secours et de journal, sans écrire sur le disque. Lors d’une réécriture, le nouveau contenu utilise l’autre slot, puis le journal est commité avant la synchronisation au mieux des copies de métadonnées. `fsck` vérifie ces métadonnées en lecture seule ; `fsck repair confirm`, réservé à root, répare les copies principale et secours après confirmation explicite. Le journal ne journalise pas les contenus des fichiers, qui conservent leurs double slots sans checksum propre.

DiskFS v2 reste **à plat** : il ne stocke ni dossiers, ni chemins imbriqués, ni owner/group/mode. Seuls les fichiers racine peuvent être synchronisés avec `write` et `rm`. Le montage ou le formatage recharge/vide le RAMFS et réinitialise son répertoire courant à `/`. La commande `format confirm` initialise le disque v2 journalisé. Elle efface la table DiskFS et ne doit jamais être utilisée sur un disque contenant des données à conserver. Si un contrôleur NVMe est déjà actif au boot, `nvme reset confirm` autorise sa réinitialisation et remonte DiskFS via NVMe sans formater le disque. Voir [les concepts et le schéma de l’étape 5](../docs/step-05-persistence.md).

DiskFS v3 est opt-in avec `format v3 confirm`. Il stocke 32 entrées de 192 octets dans 12 secteurs de répertoire, avec chemin canonique, type, slot de données, owner/group/mode et CRC32. La disposition réserve les LBA 0–12 aux métadonnées principales, 13–25 à leurs copies de secours, 26–89 et 90–153 aux données, puis 154–181 à deux slots de journal de 14 secteurs. Une image v3 exige donc au moins **182 secteurs**. Le montage importe les dossiers et fichiers imbriqués ainsi que leurs permissions dans le RAMFS ; `mkdir`, `rmdir`, `chmod`, `write` et `rm` synchronisent les chemins canoniques. Le journal et `fsck` couvrent ces métadonnées hiérarchiques, mais pas les contenus des fichiers individuellement. `format confirm` conserve le format v2 legacy pour ne pas casser les images existantes.
