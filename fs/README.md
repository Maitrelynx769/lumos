# Systèmes de fichiers de Lumos

## RAMFS

`ramfs.c` fournit un système de fichiers simple et volatile : un répertoire racine de 16 fichiers au maximum, des noms courts et des contenus alloués dans le heap du noyau.

L’API permet de créer ou remplacer un fichier, de le lire, de le lister, de le supprimer et de vider le système. Les chemins `hello.txt` et `/hello.txt` désignent le même fichier. Le shell utilise cette API pour `ls` et `cat`.

Chaque fichier RAMFS porte un owner UID/GID et un mode `rwx` owner/group/other. Les fichiers initiaux sont root `0444` ; un nouveau fichier appartient à l’utilisateur courant avec le mode `0644`. Une réécriture conserve owner, groupe et mode. Les lectures, écritures et suppressions sont contrôlées avec `accounts_check_permission` ; `chmod` est réservé à root ou au owner, et `ls -l` affiche mode/UID/GID sans divulguer le contenu sans permission de lecture. La création dans cette racine plate reste ouverte à tous les comptes : les permissions de répertoire ne sont pas encore implémentées.

Ces métadonnées sont volatiles et ne sont pas stockées dans DiskFS v2. Les fichiers chargés depuis DiskFS sont importés en root `0644` au montage. Voir [les concepts de l’étape 3](../docs/step-03-shell.md) pour l’historique du RAMFS.

## DiskFS

`diskfs.c` ajoute une persistance testée sous QEMU via la couche de blocs, qui prend en charge ATA PIO primaire master, un port SATA/AHCI et NVMe avec jusqu’à 16 namespaces énumérés, un sélectionné à la fois, avec secteurs natifs de 512 octets ou 4 Kio émulés en secteurs de 512 octets. Au boot, le noyau lit le superblock et le répertoire ; si DiskFS est valide, ses fichiers sont chargés dans le RAMFS. Sans disque formaté, le RAMFS initial reste disponible et aucune écriture disque n’a lieu.

Le format v2 utilise un superblock au LBA 0, 16 entrées de répertoire au LBA 1, deux slots de quatre secteurs par fichier et des copies de secours aux LBA 66/67. Il exige 132 secteurs. Les métadonnées ont des CRC32, une sequence et une validation croisée du superblock et du répertoire. Les anciennes images v1 restent lisibles en lecture seule. Les noms sont limités à 11 caractères et les fichiers à 2048 octets.

La commande `format confirm` est obligatoire pour initialiser le disque v2. Elle efface la table DiskFS et ne doit jamais être utilisée sur un disque contenant des données à conserver. Lors d’une réécriture, le nouveau contenu est écrit dans l’autre slot avant la commit des métadonnées ; une coupure avant commit laisse donc l’ancien slot actif. Si un contrôleur NVMe est déjà actif au boot, `nvme reset confirm` autorise sa réinitialisation et remonte DiskFS via NVMe sans formater le disque. DiskFS v2 ne persiste pas owner/group/mode ; cette extension fera l’objet d’une version v3 séparée. Voir [les concepts et le schéma de l’étape 5](../docs/step-05-persistence.md).
