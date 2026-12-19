# Lumos

Lumos est un petit système d’exploitation hobby pour PC x86_64, conçu pour être lisible, documenté et extensible. La première étape fournit une ISO bootable avec GRUB Multiboot2, un noyau 64 bits, une GDT, une IDT, des interruptions CPU et deux sorties vidéo : VGA texte et framebuffer RGB.

## Choix techniques

- **C11 freestanding + assembleur GNU + GNU ld** : le C reste lisible pour les drivers, tandis que l’assembleur traite les transitions CPU qui ne doivent pas être cachées par un compilateur. Aucune bibliothèque standard n’est liée.
- **GRUB Multiboot2** : le header permet de demander explicitement un mode graphique ou le support EGA texte. Le test a montré que le handoff BIOS du protocol Limine natif initialise un framebuffer VBE ; Multiboot2 donne ici un contrôle plus direct des deux modes.
- **Pagination 4 niveaux** : l’étape 1 installe une table identité sur les 4 premiers GiB avec des pages de 2 MiB. C’est volontairement simple ; l’allocateur et le paging avancé arrivent à l’étape 2.

Le noyau a été validé dans QEMU. Il n’a pas été testé sur du matériel réel.

## Fonctionnalités de l’étape 1

- Header Multiboot2 validé avec `grub-file`.
- Entrée 32 bits de GRUB, construction des tables de pagination et passage en long mode 64 bits.
- GDT avec sélecteurs de code et de données noyau.
- IDT de 256 portes, stubs assembleur, sauvegarde du contexte et retour par `iretq`.
- PIC remappé en `0x20`/`0x28`, toutes les IRQ masquées initialement.
- Auto-test d’interruption logicielle `int3`.
- VGA texte 80×25 à `0xB8000`.
- Framebuffer RGB 32 bits avec primitives de dessin et un petit demo.
- Sortie série COM1 pour diagnostiquer QEMU sans affichage graphique.

## Arborescence

```text
kernel/       entrée Multiboot2, pagination, lien ELF, parser et noyau
 drivers/      GDT, IDT, PIC, VGA, framebuffer et port E/S
docs/         architecture et concepts pédagogiques
fs/           emplacement du système de fichiers des étapes suivantes
ui/           emplacement du futur serveur graphique
boot/         configurations GRUB pour les variants texte et graphique
scripts/      création de l’ISO et tests QEMU
Makefile      compilation, ISO, exécution et tests
```

## Compiler et exécuter

Sur Debian/Ubuntu :

```sh
sudo apt install build-essential grub-pc-bin grub-common xorriso mtools qemu-system-x86
make
make run
```

`make run` lance le variant graphique dans QEMU avec son affichage par défaut. Pour une machine sans affichage :

```sh
make run-headless
```

Le variant VGA texte est disponible séparément :

```sh
make run-text
```

Les tests bootent les deux ISO et vérifient la série, l’auto-test `int3` et la fin de l’initialisation :

```sh
make test
make clean
```

Les artefacts sont écrits dans `build/`, qui est ignoré par Git. Les deux configurations sont `boot/grub.cfg` et `boot/grub-text.cfg`.

Sorties attendues dans la série :

```text
Multiboot2: boot information received
GDT: kernel code/data selectors installed
IDT: 256 gates installed
IDT: breakpoint int3 handled
Interrupts: enabled, PIC masked, int3 returned
Framebuffer demo: OK
```

ou, pour le variant texte :

```text
Video: EGA text at 0xB8000
VGA text mode: OK
```

## Roadmap

| Étape | Contenu | État |
|---|---|---|
| 1 | Noyau bootable, long mode, GDT, IDT, VGA et framebuffer | Implémenté et testé dans QEMU |
| 2 | Allocateur physique/virtuel, heap, PIT/APIC, PS/2 et multitâche préemptif | Non implémenté |
| 3 | Shell, commandes et système de fichiers en RAM | Non implémenté |
| 4 | Serveur graphique, fenêtres, souris et applications | Non implémenté |

## Limites volontaires de l’étape 1

- ISO BIOS x86_64 ; l’UEFI et le SMP ne sont pas encore pris en charge.
- Les modes texte et graphique sont validés par deux ISO distinctes ; il n’y a pas encore de commutation dynamique à chaud entre les deux.
- Seules les adresses inférieures à 4 GiB sont identity-mappées. Un framebuffer au-dessus de 4 GiB nécessite le travail de pagination de l’étape 2.
- Les IRQ matérielles sont masquées ; seul le chemin d’exception et le test `int3` sont exercés.
- Pas d’allocateur, de clavier, de shell, de système de fichiers, de fenêtres ou de multitâche encore.

## Documentation

- [Architecture](docs/architecture.md)
- [Concepts de l’étape 1](docs/step-01-boot.md)
- [Spécification Multiboot2](https://www.gnu.org/software/grub/manual/multiboot2/multiboot.html)
- [Manual GRUB](https://www.gnu.org/software/grub/manual/grub/grub.html)
