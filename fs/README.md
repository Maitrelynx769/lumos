# Systèmes de fichiers de Lumos

## RAMFS

`ramfs.c` fournit un système de fichiers volatile en RAM avec jusqu’à 16 fichiers et 16 dossiers, hors racine. Les noms sont limités à 31 caractères et les chemins canoniques à 127 caractères. Les contenus des fichiers sont alloués dans le heap du noyau ; les dossiers et leurs métadonnées sont également perdus au redémarrage.

L’API permet de créer, lire, lister, modifier et supprimer des fichiers, de créer et supprimer des dossiers vides, et de changer de répertoire courant. Les chemins absolus (`/projects/demo/note.txt`) et relatifs (`note.txt`, `demo/note.txt`, `../readme.txt`) sont acceptés, avec normalisation de `.`, `..`, des slashes répétés et du slash final. Le shell propose `mkdir`, `cd`, `pwd`, `rmdir` et `ls [-l] [chemin]`. `rmdir` refuse les dossiers non vides, la racine et le répertoire courant.

La racine appartient à `root:users` avec le mode `0775`, ce qui permet aux membres du groupe `users` comme alice de créer des fichiers racine tout en refusant la création à guest. Les nouveaux dossiers appartiennent à l’utilisateur courant avec le mode `0755` ; les nouveaux fichiers avec le mode `0644`. Les fichiers initiaux sont root `0444`. Les permissions owner/group/other `rwx` sont volatiles et appliquées avec `accounts_check_permission` :

- la lecture d’un fichier et son contenu nécessitent le bit de lecture du fichier et l’exécution de chaque dossier traversé ;
- l’écriture d’un fichier existant nécessite son bit d’écriture ; la création exige l’écriture et l’exécution du dossier parent ;
- le listage d’un dossier exige sa lecture ; `cd` exige son bit d’exécution ;
- la suppression d’un fichier exige son bit d’écriture ainsi que l’écriture et l’exécution du dossier parent ; `rmdir` exige ces permissions sur le parent et un dossier vide.

`chmod` est réservé à root ou au owner des fichiers et dossiers. `ls -l` affiche mode/UID/GID et ne divulgue pas le contenu d’un fichier sans permission de lecture. Les comptes et permissions ne sont pas persistants.

Ces métadonnées et cette arborescence ne sont pas stockées dans DiskFS v2. Les fichiers chargés depuis DiskFS sont importés à la racine avec owner root `0644`. Les fichiers dans les sous-dossiers restent RAM-only : `write` et `rm` ne les envoient pas à DiskFS et affichent explicitement ce fonctionnement. Voir [les concepts de l’étape 3](../docs/step-03-shell.md) pour l’historique du RAMFS.

## DiskFS

`diskfs.c` ajoute une persistance testée sous QEMU via la couche de blocs, qui prend en charge ATA PIO primaire master, un port SATA/AHCI et NVMe avec jusqu’à 16 namespaces énumérés, un sélectionné à la fois, avec secteurs natifs de 512 octets ou 4 Kio émulés en secteurs de 512 octets. Au boot, le noyau lit le superblock et le répertoire ; si DiskFS est valide, ses fichiers sont chargés dans le RAMFS. Sans disque formaté, le RAMFS initial reste disponible et aucune écriture disque n’a lieu.

Le format v2 utilise un superblock au LBA 0, 16 entrées de répertoire au LBA 1, deux slots de quatre secteurs par fichier et des copies de secours aux LBA 66/67. Il exige 132 secteurs. Les métadonnées ont des CRC32, une sequence et une validation croisée du superblock et du répertoire. Les anciennes images v1 restent lisibles en lecture seule. Les noms sont limités à 11 caractères et les fichiers à 2048 octets.

DiskFS v2 reste **à plat** : il ne stocke ni dossiers, ni chemins imbriqués, ni owner/group/mode. Seuls les fichiers racine peuvent être synchronisés avec `write` et `rm`. Le montage ou le formatage recharge/vide le RAMFS et réinitialise son répertoire courant à `/`. La commande `format confirm` est obligatoire pour initialiser le disque v2. Elle efface la table DiskFS et ne doit jamais être utilisée sur un disque contenant des données à conserver. Lors d’une réécriture, le nouveau contenu est écrit dans l’autre slot avant la commit des métadonnées ; une coupure avant commit laisse donc l’ancien slot actif. Si un contrôleur NVMe est déjà actif au boot, `nvme reset confirm` autorise sa réinitialisation et remonte DiskFS via NVMe sans formater le disque. DiskFS v2 ne persiste pas owner/group/mode ; cette extension fera l’objet d’une version v3 séparée. Voir [les concepts et le schéma de l’étape 5](../docs/step-05-persistence.md).
