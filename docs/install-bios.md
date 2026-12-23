# Installation BIOS de Lumos

## Statut de stabilité

Le socle de Lumos est désormais validé dans le périmètre QEMU documenté : boot BIOS, noyau 64 bits, mémoire, scheduler, shell, interface graphique, ATA PIO, AHCI et NVMe 512/4 Kio. DiskFS v2 legacy et DiskFS v3 arborescent utilisent des emplacements de données redondants et des métadonnées journalisées pour limiter les effets d’une coupure pendant une écriture.

L’ISO BIOS hybride peut aussi être copiée sur une image disque et bootée comme disque dur dans QEMU. **Cela ne constitue pas une validation sur votre tour physique.** La validation matérielle, les pilotes spécifiques à votre carte mère et le choix du bon périphérique restent à effectuer avant une installation réelle.

## Construire l’image installable

```sh
make install-image
```

La commande produit `build/lumos-install.img` à partir de `build/lumos.iso`. Le test suivant copie l’ISO avec le même script que l’installation et vérifie le boot depuis une image disque dans QEMU :

```sh
make test-install
```

Aucun périphérique physique n’est utilisé par cette cible.

## Installer sur une image régulière

```sh
./scripts/install-bios.sh build/lumos.iso build/lumos-install.img
```

La cible doit être un fichier régulier. Le script refuse les fichiers montés, les sources et cibles identiques et les cibles qui ne sont pas des fichiers réguliers. Il copie l’ISO hybride puis ajuste la taille de l’image à celle de la source.

## Installer sur un disque dédié

**Danger :** cette opération écrase la zone de boot et le contenu ISO sur le périphérique indiqué. Utilisez-la uniquement sur un disque dédié, sans données à conserver, après sauvegarde et vérification du nom du périphérique avec `lsblk`.

```sh
./scripts/install-bios.sh --device /dev/sdX --yes-I-UNDERSTAND-DESTRUCTIVE build/lumos.iso
```

Remplacez `/dev/sdX` par le disque entier, pas par une partition. Le script exige :

- que la cible soit un périphérique bloc ;
- le drapeau de confirmation destructif explicite ;
- l’absence de système de fichiers monté sur le disque ou ses partitions lorsqu’`lsblk` est disponible ;
- un périphérique de type `disk` avec `lsblk`, afin de refuser les partitions.

Le script ne demande pas les droits root ; utilisez vos privilèges habituels après avoir vérifié la cible. Ne lancez jamais cette commande dans les tests automatiques. Cet installateur est réservé au BIOS ; il n’installe pas Lumos en UEFI. Voir [le guide UEFI](uefi.md) pour le test live UEFI.

## Disque de données DiskFS

L’installation BIOS et DiskFS sont deux opérations distinctes. `format confirm` dans le shell initialise une **zone de données dédiée** DiskFS v2 legacy journalisée ; `format v3 confirm` initialise le format v3 arborescent avec permissions. Aucune de ces commandes n’installe le système et elles ne doivent jamais être utilisées sur le disque de boot ou sur des données à conserver. Les images v2 exigent au moins 138 secteurs de 512 octets et les images v3 au moins 182 secteurs ; les images v2 sans journal restent lisibles en mode legacy et les images v1 en lecture seule.

## Limites de validation

- Tests effectués : QEMU avec images RAW jetables, boot CD et boot disque BIOS.
- L’ISO et la clé USB UEFI sont testés sous OVMF ; voir [le guide UEFI](uefi.md).
- Non testé automatiquement : tour physique, clé USB physique, Secure Boot de production sur tour, SMP, USB mass storage, cartes SD et plusieurs contrôleurs NVMe simultanés. Le Secure Boot de test QEMU est couvert séparément.
- DiskFS v2 et v3 réduisent le risque de fichier partiel après coupure grâce à leurs double slots et à leur journal de métadonnées, mais ne journalisent pas les contenus individuellement et ne garantissent pas contre toute panne matérielle.
- Sauvegardez toujours les données avant une installation ou un formatage.
