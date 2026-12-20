# Étape 8 — backend NVMe 512 et 4 Kio

## Périmètre

L’étape 8 ajoute la detection PCI des contrôleurs NVMe et un accès DiskFS via la couche de blocs. Le sous-ensemble implémenté utilise **un namespace (NSID 1)** avec des secteurs natifs de **512 octets ou 4 Kio**. Le format 4 Kio est émulé en huit secteurs de 512 octets pour rester compatible avec DiskFS.

Ce backend ne rend pas Lumos compatible avec tous les stockages. Les autres formats de blocs, les namespaces multiples, USB mass storage et les cartes SD ne sont pas couverts par cette étape.

**Avertissement matériel :** le driver réinitialise le contrôleur NVMe après le handoff GRUB si `CC.EN` est actif. GRUB peut avoir configuré le contrôleur pendant son exploration PCI. Cette réinitialisation ne formate pas le disque, mais elle ne doit pas être faite sur un contrôleur que l’autre système utilise activement. Sur une tour physique, valider d’abord le comportement avec un disque de test et une sauvegarde.

## Detection et initialisation

Le driver recherche la classe PCI `0x01`, la sous-classe `0x08` et l’interface `0x02`. Il active Memory Space et Bus Master, lit BAR0/BAR1 et utilise les registres MMIO. La version actuelle exige une adresse BAR inférieure à 4 Go, compatible avec le mapping disponible.

La séquence d’initialisation est :

```text
PCI NVMe
  |
  +-- lecture CAP, CC et CSTS
  +-- reset si CC.EN était actif
  +-- configuration des files admin
  +-- activation du contrôleur
  +-- Identify Namespace NSID 1
  +-- création des files I/O CQ et SQ
  |
  v
backend block = nvme
```

Les files admin et I/O sont allouées statiquement sur des pages alignées de 4 Kio. Le registre CC configure :

- `IOSQES = 6`, donc des entrées SQ de 64 octets ;
- `IOCQES = 4`, donc des entrées CQ de 16 octets ;
- `MPS = 0`, donc des pages hôtes de 4 Kio.

## Files et completions

Chaque file utilise 16 entrées. Le driver écrit une commande SQE de 64 octets, met à jour la queue tail doorbell, puis attend une entrée CQE avec le phase tag attendu. Les offsets importants sont :

```text
SQE : PRP1 aux DWORDs 6–7 (offset 24)
SQE : commande spécifique aux DWORDs 10–15 (offset 40)
CQE : phase et statut sur 16 bits à l’offset 14
```

Les doorbells sont calculés avec le stride de `CAP.DSTRD`. Les completions sont vérifiées avec leur phase et leur code de statut. Les timeouts évitent une attente infinie en cas de contrôleur défectueux.

## Identify Namespace

La commande Identify Namespace utilise NSID 1 et une page de 4 Kio comme destination PRP. Le driver lit :

- `NSZE/NCAP`, exprimés en blocs logiques ;
- `FLBAS`, pour choisir l’entrée LBAF active ;
- `LBADS`, à l’offset 2 de l’entrée LBAF de 4 octets.

`LBADS = 9` (512 octets) et `LBADS = 12` (4 Kio) sont acceptés. La capacité est convertie en nombre de secteurs logiques exposés par la couche de blocs.

## Émulation des secteurs 4 Kio

Pour un namespace natif de 4 Kio, chaque bloc contient huit secteurs de 512 octets :

```text
LBA DiskFS 0–7   -> bloc NVMe 0, offsets 0, 512, ..., 3584
LBA DiskFS 8–15  -> bloc NVMe 1
...
```

La lecture lit le bloc natif complet puis copie les 512 octets demandés. L’écriture fait d’abord une lecture du bloc, remplace seulement le secteur cible, puis réécrit le bloc complet avec FUA. Les autres secteurs du bloc sont donc préservés, mais cette opération n’est pas atomique et ne remplace pas un journal DiskFS.

## Lectures, écritures et FUA

Les commandes I/O utilisent :

- `0x02` pour Read ;
- `0x01` pour Write.

L’écriture positionne le bit **FUA** (`CDW12` bit 30), afin que la complétion indique que les données ont été écrites sur le support non volatile. Le test vérifie ensuite la persistance après un second boot QEMU avec la même image.

## Test QEMU

```sh
make test-nvme
make test-nvme-4k
```

Le test 512 octets utilise :

```text
-device nvme,serial=lumos
-drive if=none,id=lumos_disk,file=<image-jetable>,format=raw
-device nvme-ns,drive=lumos_disk,nsid=1
```

Le test `nvme4k` ajoute `logical_block_size=4096,physical_block_size=4096` au namespace. Il exécute le même scénario et attend `NVME4K disk persistence across reboot: OK` pour ce variant. Le test 512 octets attend `NVME disk persistence across reboot: OK`.

Le scénario commun est `format confirm`, l’écriture de `hello.txt`, l’arrêt de QEMU, le second boot avec la même image et la relecture. `make test` exécute les deux variants. Aucun disque physique n’est accédé.

## Limites restantes

- Un seul namespace, NSID 1 ; formats natifs de 512 octets ou 4 Kio émulé.
- Pas d’autres formats de blocs, de namespaces multiples ou de namespaces en lecture seule.
- BAR doit être dans les 4 premiers GiB ; pas de mapping MMIO haut.
- Reset du contrôleur après GRUB, à valider prudemment sur matériel réel.
- Pas de NVMe-over-Fabrics, USB, carte SD ou installateur disque.
- Pas de test sur le matériel physique de l’utilisateur.
