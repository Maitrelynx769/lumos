# Étape 7 — RAM au-delà de 4 Go

## Objectif

L’étape 7 étend la gestion de la RAM physique jusqu’à **64 Go maximum**. Elle ne promet pas la prise en charge de toutes les quantités de mémoire ou de tous les contrôleurs : les adresses au-delà de cette limite ne sont pas utilisées.

Le type commercial de la RAM (DDR3, DDR4, DDR5, etc.) est principalement géré par le contrôleur mémoire et l’horloge du processeur. Le noyau n’a pas besoin d’un driver DDR distinct. Il doit en revanche lire correctement la carte mémoire Multiboot2, allouer des pages haute et les mapper dans l’espace d’adressage du CPU.

## Carte mémoire et bitmap

`physical_memory.c` conserve les entrées Multiboot2 de type `AVAILABLE`, les normalise sur des frontières de 4 Kio et les enregistre pour le mappage ultérieur. La bitmap couvre maintenant `PHYSICAL_ADDRESS_SPACE = 64 Go` au lieu de 4 Go.

L’allocateur propose :

- `physical_alloc_page()` pour une page quelconque dans la limite supportée ;
- `physical_alloc_page_below(4 Go)` pour les structures qui doivent rester dans la map basse initiale ;
- `physical_alloc_page_above(4 Go)` pour les tests de la RAM haute.

Les tables de pagination sont toujours allouées sous 4 Go. Cela évite de demander une page haute avant qu’elle ait été mappée.

## Mapping identité de la RAM haute

La table initiale de `entry.S` mappe les 4 premiers GiB avec des pages de 2 Mio. `paging_init()` parcourt ensuite les entrées disponibles et mappe la partie supérieure :

```text
RAM disponible > 4 Go
        |
        +-- parties non alignées sur 2 Mio -> pages 4 Kio
        +-- parties alignées sur 2 Mio    -> pages 2 Mio avec PS
        +-- bord de fin non aligné        -> pages 4 Kio
        |
        v
adressage identité : adresse virtuelle = adresse physique
```

Les pages de 2 Mio réduisent le nombre de tables nécessaires. Les pages 4 Kio traitent les bordures sans laisser de pages allouables non mappées. Si le mappage échoue, `kmain` s’arrête au lieu de laisser l’allocateur retourner des adresses inaccessibles.

## Auto-test

`paging_self_test()` conserve son test 4 Kio existant. Il alloue ensuite une page au-dessus de 4 Go si la machine en possède une, écrit et relit une valeur à son adresse identité, puis libère la page.

La sortie série indique :

```text
Paging: high memory access=1
```

`1` signifie qu’un accès réel à une page haute a été validé. `0` signifie qu’aucune page haute libre n’était disponible pour le test ; ce n’est pas un échec sur une machine avec seulement 4 Go ou moins.

## Test QEMU optionnel

```sh
make test-high-memory
```

La cible utilise `4608M` (4,5 Gio), donc plus de 4 Go, et vérifie explicitement `Paging: high memory access=1`. Elle n’est pas incluse dans `make test` pour éviter de réserver beaucoup de RAM sur les runners CI. La machine hôte doit pouvoir allouer cette quantité à QEMU.

Le test a été validé dans le sandbox avec 4,5 Gio. Un test avec 8 Gio n’a pas pu être lancé ici car QEMU ne pouvait pas réserver cette quantité de RAM hôte.

## Limites

- 64 Go maximum dans la bitmap et les mappages ; pas de support au-delà.
- La map identité haute concerne la RAM disponible rapportée par Multiboot2, pas tous les registres MMIO haute.
- Pas de gestion NUMA, de troues mémoire dynamique ou de réserve de pages réservées au-delà des entrées Multiboot2.
- Le test de la RAM haute est fait sous QEMU, pas sur le matériel physique.
- Les backends de stockage ATA/AHCI existants sont indépendants de cette extension ; NVMe, USB et cartes SD ne sont pas incluses par cette étape.
