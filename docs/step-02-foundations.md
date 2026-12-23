# Étape 2 — mémoire, drivers et multitâche

Cette étape transforme le noyau de boot en une petite base exécutable. Elle ajoute l’allocation de pages, un heap, le timer PIT, le clavier PS/2 et un scheduler round-robin préemptif. Elle ne comprend pas encore l’APIC, le shell ou un système de fichiers.

## 1. Carte mémoire et allocateur physique

GRUB fournit dans le tag Multiboot2 `MMAP` une liste de régions :

```text
base physique -> longueur -> type
                              |
                              +-- type 1 : RAM disponible
                              +-- autres types : à préserver
```

`kernel/multiboot2.c` lit ces entrées avec des bornes. `kernel/physical_memory.c` construit ensuite un bitmap pour les 4 GiB gérés à cette étape :

```text
bit à 0 -> page libre
bit à 1 -> page occupée ou non disponible
```

Les pages sont réservées si elles :

- sont dans les premiers 1 MiB ;
- chevauchent le noyau entre `kernel_start` et `kernel_end` ;
- chevauchent la structure d’informations Multiboot2.

Cette dernière réservation est importante : GRUB peut placer cette structure après le noyau, dans une RAM sinon disponible. `physical_alloc_page` marque une page comme occupée et la retourne ; `physical_free_page` la libère. L’auto-test alloue deux pages distinctes, écrit des motifs différents et vérifie qu’elles ne se confondent pas.

```text
physical_alloc_page()
        |
        v
parcours du bitmap
        |
        +-- page trouvée -> marque used -> retourne base page
        |
        +-- aucune page -> retourne 0
```

La limite de cette étape est volontaire : les adresses supérieures à 4 GiB ne sont pas gérées par ce bitmap. L’étape 7 étend la gestion jusqu’à 64 GiB.

## 2. Pagination 4 niveaux

La table initiale de `kernel/entry.S` utilise des pages de 2 MiB pour identity-maper les 4 premiers GiB. L’étape 2 ajoute `kernel/paging.c` pour manipuler des tables de pages 4 Kio :

```text
adresse virtuelle 64 bits
        |
        +-- 9 bits -> PML4
        +-- 9 bits -> PDPT
        +-- 9 bits -> PD
        +-- 9 bits -> PT
        +-- 12 bits -> offset dans la page 4 Kio
```

`next_table` crée les tables manquantes si nécessaire. `paging_map_page` inscrit ensuite l’adresse physique et les flags, puis exécute `invlpg` pour invalider l’entrée TLB. `paging_unmap_page` efface l’entrée et fait le même flush.

Le self-test choisit une adresse virtuelle libre, associe une page physique, écrit un motif à travers les deux adresses et vérifie qu’elles désignent le même stockage. Il démonte ensuite le mapping.

**Limite :** si une entrée PD existe déjà avec `PAGE_PS`, elle décrit une grande page de 2 MiB. Le code ne la divise pas encore en 512 pages de 4 Kio ; le mapping direct dans cette plage retourne une erreur. Le self-test utilise donc une adresse hors de la map identité initiale.

## 3. Heap à slabs

`kernel/heap.c` utilise des classes de taille :

```text
16, 32, 64, 128, 256, 512, 1024, 2048 octets
```

Chaque page de slab commence par un petit en-tête :

```text
struct slab_page
  magic, class_index
  object_start, total_objects, free_objects
  next
        |
        v
objets de la classe, chacun contenant un pointeur free list quand il est libre
```

`kmalloc(size)` choisit la plus petite classe suffisante, crée une page de slab si la liste est vide, puis retire un objet de la liste. `kfree` replace l’objet dans sa liste. Le self-test alloue trois tailles, écrit des motifs, libère les objets et vérifie qu’un objet libéré peut être réutilisé.

C’est un allocateur pédagogique, pas encore un allocateur durci contre les doubles libérations ou les pointeurs invalides.

## 4. PIT, PIC et clavier

Le PIT canal 0 est programmé en mode 3 avec un diviseur calculé depuis 1 193 182 Hz. À 100 Hz, il produit un IRQ0 environ toutes les 10 ms. Le PIC est remappé ainsi :

```text
IRQ0 -> vecteur 32 (0x20) -> timer_tick + scheduler
IRQ1 -> vecteur 33 (0x21) -> clavier
```

Le handler envoie un EOI au PIC. `pic_enable_irq` démasque seulement les IRQ demandés ; les autres restent masqués après `pic_init`.

Le driver clavier lit le scancode set 1 sur le port `0x60`, ignore les codes de release et les codes étendus `0xE0`, traduit les touches de base avec une table et stocke les caractères dans un tampon circulaire de 128 octets. `keyboard_getchar` ne bloque pas : il retourne `-1` si le tampon est vide.

L’APIC et le HPET ne sont pas utilisés dans cette étape. Le passage à un timer APIC sera une évolution séparée.

## 5. Frame d’interruption et changement de contexte

Les stubs de `drivers/idt.S` sauvegardent les registres généraux, puis passent l’adresse de la pile au handler C. En long mode, le frame complet utilisé par le retour `iretq` est :

| Offset | Champ |
|---|---|
| `0x00–0x77` | `r15` à `rax` (15 qwords) |
| `0x78` | `vector` |
| `0x80` | `error_code` |
| `0x88` | `rip` |
| `0x90` | `cs` |
| `0x98` | `rflags` |
| `0xa0` | `rsp` |
| `0xa8` | `ss` |
| `0xb0` | fin du frame ; pile interrompue |

La taille totale est donc 176 octets (`0xb0`). Les qwords `rsp` et `ss` ne sont pas optionnels dans ce chemin long mode : `iretq` les consomme pour restaurer la pile. Omettre ces deux qwords lors d’un changement de tâche produit un retour avec `RSP=0` et `SS=0`.

Pour une nouvelle tâche, le scheduler construit ce frame sur une page physique :

```text
haut de page
    |
    | RSP initial = haut de page - 8 (alignement ABI)
    v
ss, rsp, rflags, cs, rip
    |
    | registres sauvegardés + vector + error_code
    v
entrée de la tâche
```

Le scheduler conserve aussi le contexte de boot comme première tâche. À chaque IRQ0 :

```text
Task A interruptée
    |
    | save frame A
    v
choix du task B en round-robin
    |
    | copie du frame B sur la pile de B
    | scheduler_resume_frame = adresse de ce frame
    v
assembleur : RSP = scheduler_resume_frame
    |
    | pop registres + add rsp, 16
    v
iretq -> Task B
```

Les tâches sont des fonctions `void (*)(void)` qui ne doivent pas retourner. Le scheduler actuel ne fait pas de protection mémoire entre elles : elles partagent la map identité du noyau.

## 6. Clavier et vérification

```sh
make test
make test-keyboard
```

Les tests vérifient :

```text
Physical memory: self-test OK
Paging: self-test OK
Heap: self-test OK
Scheduler: preemptive switch OK
Framebuffer demo: OK
VGA text mode: OK
Keyboard: sendkey echo OK
```

Le test clavier envoie `a`, `b` puis `Entrée` avec le moniteur QEMU et contrôle l’echo série. Les deux variantes d’ISO restent nécessaires pour tester séparément le framebuffer RGB et le mode texte EGA.
