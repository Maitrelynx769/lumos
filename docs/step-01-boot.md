# Étape 1 — concepts du noyau bootable

> Ce document décrit l’état validé de l’étape 1. L’étape 2 ajoute les allocateurs, le PIT/PIC, le clavier et le scheduler ; voir [les concepts de l’étape 2](step-02-foundations.md).

## 1. Du mode protégé de GRUB au long mode

GRUB entre dans le noyau en mode protégé 32 bits. Le but de `kernel/entry.S` est de construire un environnement 64 bits sans dépendre des tables de GRUB.

```text
GRUB (32 bits)
    |
    | CR4.PAE = 1
    | CR3 = adresse de PML4
    | EFER.LME = 1
    | CR0.PG = 1
    v
Far jump vers le sélecteur de code 64 bits
    |
    v
gdt_flush / segments données + pile 64 bits
    |
    v
kmain(magic, information_multiboot)
```

La GDT de transition utilise le sélecteur `0x08` pour le code et `0x10` pour les données. Le noyau installe ensuite sa propre GDT avec `gdt_init`.

## 2. Paging à 4 niveaux

Un adressage x86_64 à 4 niveaux traverse :

```text
PML4 (9 bits) -> PDPT (9 bits) -> PD (9 bits) -> table de pages (9 bits)
```

L’étape 1 utilise de grandes pages de 2 MiB au niveau PD, donc la dernière table de pages 4 Kio n’est pas nécessaire. Le schéma concret est :

```text
virtual 0x00000000–0xFFFFFFFF
        |
        v
PML4[0] -> PDPT -> PD0..PD3 -> 2048 pages de 2 MiB
        |
        v
physical 0x00000000–0xFFFFFFFF
```

C’est une map identité : adresse virtuelle = adresse physique. Elle rend le VGA et le framebuffer accessibles simplement, mais ne constitue pas encore un allocateur de pages.

## 3. GDT et segments

La GDT contient :

| Index | Sélecteur | Usage |
|---|---|---|
| 0 | `0x00` | entrée nulle |
| 1 | `0x08` | code noyau 64 bits |
| 2 | `0x10` | données noyau |

`lgdt` charge le descripteur. Le far jump recharge `CS` ; `gdt_flush` recharge aussi `DS`, `ES`, `FS`, `GS` et `SS`. En long mode, les bases et limites de segmentation sont largement ignorées, mais des descripteurs valides restent nécessaires.

## 4. IDT et interruptions

L’IDT contient 256 portes de 16 octets. Chaque porte donne :

- le sélecteur de code ;
- l’adresse du stub assembleur ;
- le type `0x8E` : porte d’interruption 64 bits présente, DPL 0.

```text
Événement CPU
    |
    | pousse RIP, CS, RFLAGS (+ error code si prévu)
    v
Stub spécifique au vecteur
    |
    | vecteur + error code factice si nécessaire
    | sauvegarde des registres
    v
isr_common
    |
    v
isr_handler(struct interrupt_frame *)
    |
    | restauration des registres
    | add rsp, 16
    v
iretq
```

Les exceptions qui fournissent déjà un error code ne doivent pas en ajouter un second. Les stubs gèrent cette différence. Le handler traite `int3` comme un auto-test non fatal et envoie un EOI pour les IRQ. Les fautes venant d’un processus utilisateur sont enregistrées dans un core dump en mémoire puis gérées par le scheduler. Les exceptions fatales du noyau affichent `KERNEL EXCEPTION`, le vecteur, le code d’erreur, `CR2` pour une page fault et `RIP` sur la sortie série et le VGA texte, puis s’arrêtent explicitement.

Le PIC est remappé pour éviter les collisions avec les exceptions CPU :

```text
IRQ 0–7  -> vecteurs 32–39 (0x20–0x27)
IRQ 8–15 -> vecteurs 40–47 (0x28–0x2F)
```

Tous les masques sont positionnés à `0xFF` pour cette étape. `sti` active les interruptions maskables, et `int3` prouve que le chemin IDT/stub/handler/iretq fonctionne.

## 5. Changement de contexte — notion pour l’étape 2

Un changement de contexte est une généralisation de la sauvegarde faite par les stubs d’interruption :

```text
Task A en cours
    |
    | save RSP, RIP, RFLAGS, registres calendriers
    v
Task A -> file des tâches prêtes
    |
    v
Scheduler choisit Task B
    |
    | restore RSP, RIP, RFLAGS, registres de Task B
    v
Task B reprend après sa précédente suspension
```

L’étape 1 ne fait pas de multitâche. La structure `interrupt_frame` et le principe `save -> choose -> restore -> iretq` constituent la base sur laquelle le scheduler préemptif pourra s’appuyer.

## 6. VGA texte puis framebuffer

Le driver VGA écrit des words de 16 bits à `0xB8000` : octet de caractère puis octet d’attribut. Le driver framebuffer utilise l’adresse, le pitch, la largeur, la hauteur et les masques de couleurs fournis par Multiboot2.

```text
Texte : caractères + attributs -> mémoire VGA 0xB8000
Graphique : RGB -> pixels -> adresse + y * pitch + x * 4
```

Le demo graphique dessine un fond, un bandeau, des rectangles et du texte avec une petite police 5×7. Il ne fait pas encore de gestion de fenêtres ou de souris.

## 7. Vérification

```sh
make test
```

Le test vérifie notamment :

```text
IDT: breakpoint int3 handled
Interrupts: enabled, PIC masked, int3 returned
Framebuffer demo: OK
```

pour le variant graphique, et :

```text
Video: EGA text at 0xB8000
VGA text mode: OK
```

pour le variant texte. Les captures QEMU de développement ont également été inspectées : le VGA affiche le message du noyau et le framebuffer affiche le demo 1024×768.
