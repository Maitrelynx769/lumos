# Architecture de Lumos

## Vue d’ensemble

```text
ISO GRUB BIOS
      |
      v
Multiboot2 header + informations de boot
      |
      v
kernel/entry.S (32 bits)
  - pile et GDT de transition
  - PML4 -> PDPT -> 4 PD -> pages 2 MiB
  - CR4.PAE, EFER.LME, CR0.PG
  - far jump vers du code 64 bits
      |
      v
kernel/main.c (64 bits)
  - validation du magic Multiboot2
  - GDT noyau et IDT
  - PIC remappé et masqué
  - auto-test int3
      |
      +----> drivers/vga.c         mode texte 80x25
      +----> drivers/framebuffer.c mode RGB 32 bits
      +----> drivers/serial.c      diagnostic COM1
```

Le noyau est lié à `1 MiB`. La pagination identité permet au code, aux données, au VGA et au framebuffer QEMU d’utiliser leurs adresses physiques directement. Cette simplification sera remplacée progressivement par un vrai allocateur virtuel à l’étape 2.

## Responsabilités des dossiers

| Chemin | Responsabilité |
|---|---|
| `kernel/entry.S` | Header Multiboot2, transition 32/64 bits et tables initiales |
| `kernel/linker.ld` | Layout ELF à `1 MiB` |
| `kernel/multiboot2.c` | Lecture bornée des tags d’information et du framebuffer |
| `kernel/main.c` | Ordre d’initialisation et auto-tests |
| `drivers/gdt.*` | Descripteur GDT et rechargement des segments |
| `drivers/idt.*` | Portes d’interruption, stubs et handler C |
| `drivers/pic.*` | Remappage et EOI du PIC 8259 |
| `drivers/vga.c` | Tampon texte VGA 80×25 |
| `drivers/framebuffer.c` | Pixels, rectangles, glyphes et demo |
| `drivers/serial.c` | Sortie COM1 pour les tests headless |
| `fs/`, `ui/` | Frontières prévues pour les étapes 3 et 4 |

## Pagination initiale

```text
CR3
 |
 v
PML4[0] -----------> PDPT
                       |
                       +--> PDPT[0] --> PD0 --> 512 pages de 2 MiB
                       +--> PDPT[1] --> PD1 --> 512 pages de 2 MiB
                       +--> PDPT[2] --> PD2 --> 512 pages de 2 MiB
                       +--> PDPT[3] --> PD3 --> 512 pages de 2 MiB
```

Chaque entrée de page a les bits `PRESENT`, `RW` et `PS`. Les 2048 entrées couvrent `0x00000000–0xFFFFFFFF`. Le code active PAE, puis `EFER.LME`, puis `CR0.PG`, et termine par un far jump vers le sélecteur de code 64 bits.

Exemples d’adresses dans QEMU :

```text
0x00100000  noyau
0x000B8000  mémoire texte VGA
0xFD000000  framebuffer graphique QEMU (adresse observée)
```

L’adresse du framebuffer est lue dans le tag Multiboot2 ; elle n’est pas codée en dur dans le driver.

## Séparation texte/graphique

Le variant graphique contient un tag d’en-tête framebuffer de type 5 demandant `1024x768x32`. Le variant texte ne contient pas ce tag : il déclare le support EGA avec le tag console de type 4. GRUB choisit alors le mode texte et fournit un tag d’information de type 8 avec `memory_model = 2` et l’adresse `0xB8000`.

Cette distinction est importante : dans GRUB, la présence d’un tag framebuffer dans le header force la console framebuffer, même si sa profondeur vaut zéro. Les deux variants bootent directement dans le mode demandé ; aucune commutation dynamique à chaud n’est implémentée à ce stade.

## Frontières futures

Le parser Multiboot2 ne dépend pas du driver graphique. Il produit une `struct framebuffer_info`, ce qui permet de changer de bootloader sans réécrire les primitives de dessin. De la même façon, les stubs IDT passent un `struct interrupt_frame` au handler C ; le scheduler de l’étape 2 pourra réutiliser cette sauvegarde pour les changements de contexte.
