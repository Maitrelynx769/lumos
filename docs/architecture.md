# Architecture de Lumos

## Vue d’ensemble

```text
ISO GRUB BIOS / UEFI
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
  - PIC remappé
  - allocateur physique et auto-test
  - mappings 4 Kio et auto-test
  - heap à slabs et auto-test
  - RAMFS et auto-test
  - ATA PIO, PCI/AHCI/NVMe et couche de blocs pour DiskFS
  - scheduler, PIT 100 Hz et clavier PS/2
  - shell interactif et console VGA/série
  - bureau graphique, fenêtres, souris et horloge
      |
      +----> drivers/vga.c         mode texte 80x25
      +----> drivers/framebuffer.c mode RGB 32 bits
      +----> drivers/serial.c      diagnostic COM1
```

Le noyau est lié à `1 MiB`. La pagination identité permet au code, aux données, au VGA et au framebuffer QEMU d’utiliser leurs adresses physiques directement. L’étape 2 ajoute des mappings 4 Kio sans supprimer cette map initiale.

## Responsabilités des dossiers

| Chemin | Responsabilité |
|---|---|
| `kernel/entry.S` | Header Multiboot2, transition 32/64 bits et tables initiales |
| `kernel/linker.ld` | Layout ELF à `1 MiB` et bornes du noyau |
| `kernel/multiboot2.c` | Lecture bornée des tags d’information, du framebuffer et de la carte mémoire |
| `kernel/physical_memory.c` | Bitmap des pages physiques et réservations |
| `kernel/paging.c` | Mapping 4 Kio, demapping et invalidation TLB |
| `kernel/heap.c` | Allocation par slabs et classes de taille |
| `kernel/scheduler.c` | Tâches, frames de contexte et round-robin |
| `kernel/console.c` | Sortie unifiée VGA et série |
| `kernel/shell.c` | Édition de ligne et commandes interactives |
| `fs/ramfs.c` | Fichiers et dossiers en RAM, chemins, permissions, listing et vidage |
| `fs/diskfs.c` | Dispatch DiskFS v2/v3, double slot v2, journal de métadonnées, fsck et persistance |
| `fs/diskfs_v3.c` | DiskFS v3 arborescent, permissions persistantes, journal et fsck |
| `kernel/main.c` | Ordre d’initialisation et auto-tests |
| `drivers/gdt.*` | Descripteur GDT et rechargement des segments |
| `drivers/idt.*` | Portes d’interruption, stubs et handler C |
| `drivers/pic.*` | Masques, remappage et EOI du PIC 8259 |
| `drivers/timer.c` | PIT canal 0 et compteur de ticks |
| `drivers/ata.c` | IDENTIFY, lecture/écriture PIO LBA28 et cache flush |
| `drivers/ahci.c` | PCI, registres AHCI, DMA SATA et FLUSH CACHE |
| `drivers/nvme.c` | PCI, files NVMe, énumération/sélection de namespaces, DMA et FUA |
| `drivers/block.c` | Sélection du backend AHCI, NVMe ou ATA PIO pour DiskFS |
| `drivers/keyboard.c` | Scancode set 1 et tampon de caractères |
| `drivers/mouse.c` | Paquets PS/2, boutons et position du curseur |
| `drivers/vga.c` | Tampon texte VGA 80×25 |
| `drivers/framebuffer.c` | Pixels, rectangles, glyphes et demo |
| `drivers/serial.c` | Sortie COM1 pour les tests headless |
| `ui/server.c` | Bureau, fenêtres, barre des tâches et curseur |
| `ui/terminal.c` | Buffer texte et défilement du terminal graphique |

## Pagination initiale et pagination 4 Kio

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

Chaque entrée de page initiale a les bits `PRESENT`, `RW` et `PS`. Les 2048 entrées couvrent `0x00000000–0xFFFFFFFF`. Le code active PAE, puis `EFER.LME`, puis `CR0.PG`, et termine par un far jump vers le sélecteur de code 64 bits.

`kernel/paging.c` utilise les quatre niveaux jusqu’à une table de pages 4 Kio pour les adresses qui ne sont pas déjà couvertes par une grande page. Un mapping appelle `invlpg` après modification. Les grandes pages existantes ne sont pas encore divisées ; cette limite est documentée dans [les concepts de l’étape 2](step-02-foundations.md).

L’étape 7 étend la bitmap et les mappings jusqu’à 64 Go. `paging_init()` mappe la RAM disponible au-dessus de 4 Go en identité avec des pages 2 Mio et des pages 4 Kio pour les bordures. Les tables de pagination restent allouées sous 4 Go. Le détail et le test 4,5 Gio sont dans [les concepts de l’étape 7](step-07-high-memory.md).

Exemples d’adresses dans QEMU :

```text
0x00100000  noyau
0x000B8000  mémoire texte VGA
0xFD000000  framebuffer graphique QEMU (adresse observée)
```

L’adresse du framebuffer est lue dans le tag Multiboot2 ; elle n’est pas codée en dur dans le driver.

## Interruptions et changement de contexte

Le PIC est remappé pour éviter les collisions avec les exceptions CPU :

```text
IRQ 0–7  -> vecteurs 32–39 (0x20–0x27)
IRQ 8–15 -> vecteurs 40–47 (0x28–0x2F)
```

Les masques sont initialement à `0xFF`, puis le PIT et le clavier démasquent leurs IRQ. Le stub assembleur sauvegarde les registres et appelle `isr_handler`. Pour IRQ0, le handler incrémente le timer, envoie l’EOI et appelle le scheduler.

Le scheduler sauvegarde le frame complet de la tâche interrompue, choisit la suivante et copie son frame sur sa pile. `scheduler_resume_frame` indique à l’assembleur quelle pile restaurer avant les `pop` et le `iretq`. Le format exact, y compris `rsp` et `ss`, est expliqué dans [les concepts de l’étape 2](step-02-foundations.md).

## Shell et RAMFS

Le clavier remplit un tampon circulaire ; `shell_run` en consomme les caractères pour éditer une ligne de 128 caractères. Une fois la ligne validée, `shell_execute` transmet la commande. `console.c` duplique la sortie sur le VGA et la série COM1.

```text
keyboard IRQ1 -> tampon -> shell -> console -> VGA + COM1
                              |
                              +--> ps / meminfo
                              +--> ls / cat -> fs/ramfs.c
                              +--> write / rm -> fs/ramfs.c + fs/diskfs.c
```

Le RAMFS garde les fichiers, dossiers et contenus dans la RAM. Les contenus sont alloués avec le heap ; le shell conserve un répertoire courant et normalise les chemins absolus/relatifs avec `.` et `..`. `ls` énumère les entrées du dossier demandé et `cat` retourne le pointeur et la taille d’un fichier. Au boot, `diskfs_init` utilise la couche de blocs pour lire AHCI, NVMe ou ATA PIO seulement si un disque est présent : un DiskFS valide est chargé dans le RAMFS, sinon les fichiers initiaux restent en RAM. Un contrôleur NVMe déjà actif n’est pas réinitialisé automatiquement ; `nvme reset confirm` demande cette action puis remonte DiskFS avec `diskfs_init_nvme`.

DiskFS v2 legacy reste à plat et ne synchronise que les fichiers racine. DiskFS v3, activé avec `format v3 confirm`, persiste l’arborescence, les fichiers imbriqués et leurs owner/group/mode ; `mkdir`, `rmdir`, `chmod`, `write` et `rm` synchronisent les chemins canoniques. Les deux formats utilisent des CRC32, des sequences, des copies de secours et un journal de métadonnées. Le nouveau contenu est écrit dans l’autre slot avant le commit des métadonnées, ce qui permet de retrouver l’ancienne version après une coupure. `fsck` contrôle ces métadonnées en lecture seule et `fsck repair confirm` répare les copies comme root. Les anciennes images v1 restent lisibles en lecture seule. Sur le variant graphique, `ui/server.c` dessine aussi le buffer du terminal dans une fenêtre ; la sortie série reste disponible pour les tests headless. Les layouts et limites sont détaillés dans [l’étape 5](step-05-persistence.md), et l’installation BIOS dans [l’installateur](install-bios.md).

## Bureau graphique

`ui/server.c` repeint le fond, deux fenêtres, la barre des tâches et le curseur. La souris PS/2 est gérée sur IRQ12 (vecteur 44) ; ses paquets mettent à jour la position et les boutons. Une pression sur la barre de titre active un glissement, **X** ferme une fenêtre et la barre des tâches la rouvre.

Le terminal graphique utilise le même buffer que la console du shell. L’horloge affiche `timer_ticks() / 100`, donc l’uptime et non une heure temps réel. Le rendu est limité à environ 20 images par seconde. Voir [les concepts de l’étape 4](step-04-graphical.md).

## Séparation texte/graphique

Le variant graphique contient un tag d’en-tête framebuffer de type 5 demandant `1024x768x32`. Le variant texte ne contient pas ce tag : il déclare le support EGA avec le tag console de type 4. GRUB choisit alors le mode texte et fournit un tag d’information de type 8 avec `memory_model = 2` et l’adresse `0xB8000`.

Cette distinction est importante : dans GRUB, la présence d’un tag framebuffer dans le header force la console framebuffer, même si sa profondeur vaut zéro. Les deux variants bootent directement dans le mode demandé ; aucune commutation dynamique à chaud n’est implémentée à ce stade.

## Isolation des processus

L’étape 3 ajoute un TSS et des sélecteurs de code/données utilisateur. Chaque processus dispose de sa propre PML4, clonée depuis la table noyau, et d’une région utilisateur de 2 Mio à `0x0000008000000000`. Le scheduler change de `CR3` et de pile noyau TSS lors d’un changement de contexte. L’auto-test `paging_process_self_test` mappe la même adresse virtuelle vers deux pages physiques différentes et vérifie que chaque `CR3` lit sa propre valeur. Le test QEMU `make test-process` observe ensuite une tâche avec `CPL=3` et un `RIP` dans cette région.

Le shell et les tâches Idle existantes restent en contexte noyau. L’étape 4 ajoute un core dump volatile avec `coredump`, trois redémarrages en place d’un processus utilisateur fautif puis l’arrêt de ce processus par watchdog. Le redémarrage réinitialise la pile utilisateur sans changer de `CR3` ; les ressources du processus zombie restent réservées jusqu’au reboot. Il n’y a pas encore de chargeur ELF, d’appels système utilisateur ni de core dump persistant ; la région utilisateur est limitée à 2 Mio.

## Comptes et permissions

L’étape 5 ajoute une base en mémoire avec les comptes de développement `root`, `alice`, `bob` et `guest`, ainsi que les groupes `root`, `users`, `admins` et `guests`. Alice appartient aux groupes `users` et `admins`. Le shell propose `login`, `logout`, `whoami` et `groups` ; le mot de passe n’est pas echoé pendant la saisie. Les mots de passe sont stockés sous forme d’empreinte SHA-256 salée, sans mot de passe en clair.

L’API `accounts_check_permission` applique les bits owner/group/other `rwx`, les groupes supplémentaires et le contournement root. Les auto-tests couvrent SHA-256, l’authentification, les groupes multiples et ces permissions. Les comptes et mots de passe sont uniquement destinés au développement ; le hachage salé rapide n’est pas un stockage de mots de passe de production. Les comptes ne sont pas persistants et l’authentification réseau/PAM n’est pas implémentée. RAMFS applique ces permissions aux fichiers et dossiers avec owner/group/mode volatils et les commandes `chmod`/`ls -l` : lecture pour lister, exécution pour traverser ou `cd`, écriture du parent pour créer ou supprimer. La racine est `root:users 0775` et les nouveaux dossiers sont `0755`. DiskFS v2 ne persiste pas ces métadonnées ni l’arborescence. DiskFS v3 les persiste avec l’arborescence, mais la base des comptes et mots de passe reste volatile.

## Framework de drivers et USB HID

Le registre commun `driver_register_device`/`driver_register_driver` associe les périphériques PCI et USB à leurs drivers. Le driver UHCI énumère les ports racine et les hubs synchrones au boot et fournit les transferts de contrôle et interrupt IN ; la couche HID connecte les claviers et souris boot aux chemins clavier/souris existants. Le détail, les tests `make test-usb-hid` et `make test-usb-hub`, et les limites sont dans [le guide du framework](driver-framework.md).

## Frontières futures

Le parser Multiboot2 ne dépend pas du driver graphique. Il produit une `struct framebuffer_info`, ce qui permet de changer de bootloader sans réécrire les primitives de dessin. Les allocateurs, le RAMFS, DiskFS, le shell et le bureau sont isolés dans leurs propres modules pour permettre ensuite un allocateur virtuel par processus, les ports AHCI supplémentaires, les BAR hauts, les autres formats NVMe, USB/SD, Secure Boot de production, l’installateur UEFI interne et une composition graphique plus avancée.
