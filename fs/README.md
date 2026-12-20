# Systèmes de fichiers de Lumos

## RAMFS

`ramfs.c` fournit un système de fichiers simple et volatile : un répertoire racine de 16 fichiers au maximum, des noms courts et des contenus alloués dans le heap du noyau.

L’API permet de créer ou remplacer un fichier, de le lire, de le lister, de le supprimer et de vider le système. Les chemins `hello.txt` et `/hello.txt` désignent le même fichier. Le shell utilise cette API pour `ls` et `cat`.

Le RAMFS ne gère pas les sous-répertoires ni les permissions. Voir [les concepts de l’étape 3](../docs/step-03-shell.md).

## DiskFS

`diskfs.c` ajoute une persistance expérimentale via la couche de blocs, qui prend en charge ATA PIO primaire master, un port SATA/AHCI et NVMe NSID 1 avec secteurs natifs de 512 octets ou 4 Kio émulés en secteurs de 512 octets. Au boot, le noyau lit le superblock et le répertoire ; si DiskFS est valide, ses fichiers sont chargés dans le RAMFS. Sans disque formaté, le RAMFS initial reste disponible et aucune écriture disque n’a lieu.

Le format utilise un superblock au LBA 0, 16 entrées de répertoire au LBA 1 et quatre secteurs de données par fichier. Les métadonnées ont des CRC32, une sequence et des copies de secours aux LBA 66/67 ; le formatage exige 68 secteurs, tandis que les anciennes images de 66 secteurs restent montables. Les noms sont limités à 11 caractères et les fichiers à 2048 octets. Voir [les concepts et le schéma de l’étape 5](../docs/step-05-persistence.md).

La commande `format confirm` est obligatoire pour initialiser le disque. Elle efface la table DiskFS et ne doit jamais être utilisée sur un disque contenant des données à conserver. Si un contrôleur NVMe est déjà actif au boot, `nvme reset confirm` autorise sa réinitialisation et remonte DiskFS via NVMe sans formater le disque. Les commandes `write` et `rm` synchronisent le RAMFS avec DiskFS lorsque celui-ci est actif.
