# Lumos

Lumos est un petit système d’exploitation hobby pour PC x86_64, conçu pour être lisible, documenté et extensible. Les étapes 1 à 8 fournissent des ISO bootables BIOS et UEFI avec GRUB Multiboot2, un noyau 64 bits, la gestion de la RAM jusqu’à 64 Go, plusieurs drivers, un multitâche préemptif simple et une persistance ATA/AHCI/NVMe testée sous QEMU.

## Choix techniques

- **C11 freestanding + assembleur GNU + GNU ld** : le C reste lisible pour les drivers, tandis que l’assembleur traite les transitions CPU qui ne doivent pas être cachées par un compilateur. Aucune bibliothèque standard n’est liée.
- **GRUB Multiboot2** : le header demande explicitement un mode graphique ou le support EGA texte. Les chemins BIOS VBE et UEFI GOP sont testés ; Multiboot2 donne un contrôle direct du mode demandé.
- **Pagination 4 niveaux** : l’étape 1 installe une table identité sur les 4 premiers GiB avec des pages de 2 MiB. L’étape 2 ajoute un allocateur physique, des mappings 4 Kio et des auto-tests.

Le socle QEMU est stable pour les fonctionnalités documentées, y compris SATA/AHCI, NVMe et le boot UEFI sous OVMF. L’installateur BIOS est testé sur images disque. **La tour physique n’a pas été validée :** Secure Boot de production, les pilotes propres à votre matériel et le choix du disque restent à vérifier avant une installation bare-metal.

## Fonctionnalités

### Étape 1 — noyau bootable

- Header Multiboot2 validé avec `grub-file`.
- Entrée 32 bits de GRUB, construction des tables de pagination et passage en long mode 64 bits.
- GDT avec sélecteurs de code et de données noyau.
- IDT de 256 portes, stubs assembleur, sauvegarde du contexte et retour par `iretq`.
- PIC remappé en `0x20`/`0x28`.
- Auto-test d’interruption logicielle `int3`.
- VGA texte 80×25 à `0xB8000`.
- Framebuffer RGB 32 bits avec primitives de dessin et un petit demo.
- Sortie série COM1 pour diagnostiquer QEMU sans affichage graphique.

### Étape 2 — fondations du noyau

- Carte mémoire Multiboot2 et allocateur de pages physiques par bitmap, extensible jusqu’à 64 Go avec mapping de la RAM haute.
- Réservation du bas de mémoire, du noyau et des pages contenant les informations Multiboot2.
- Mapping et demapping de pages 4 Kio avec `invlpg`, plus un auto-test de paging.
- Heap à slabs avec des classes de 16 à 2048 octets et auto-test d’allocation/réutilisation.
- PIT canal 0 à 100 Hz et IRQ0 via le PIC 8259.
- Clavier PS/2, scancode set 1, tampon circulaire et lecture non bloquante.
- Scheduler round-robin préemptif avec trois contextes : le contexte de boot et deux tâches idle.
- Echo des caractères clavier sur la sortie série.

### Étape 3 — shell et RAMFS

- Système de fichiers volatile en RAM avec dossiers, chemins absolus/relatifs et normalisation `.`/`..`.
- Fichiers initiaux `hello.txt`, `readme.txt` et `motd.txt`, avec auto-test du RAMFS.
- Console VGA et série, édition de ligne et prompt `lumos> `.
- Commandes `help`, `clear`, `echo`, `ps`, `meminfo`, `setup`, `cat`, `ls`, `mkdir`, `cd`, `pwd` et `rmdir`.
- Informations sur les tâches du scheduler et la mémoire physique.
- Clavier QWERTY/AZERTY avec Shift et touches F1–F4 pour le configurateur.

### Étape 4 — bureau graphique minimal

- Serveur graphique avec fenêtres Terminal et Clock, barre des tâches et curseur souris.
- Déplacement des fenêtres par leur barre de titre, fermeture avec **X** et réouverture depuis la barre des tâches.
- Terminal graphique alimenté par le shell existant et buffer texte avec défilement.
- Souris PS/2 sur IRQ12 avec paquets signés, boutons et auto-test.
- Horloge uptime basée sur le PIT 100 Hz.

### Étape 5 — persistance ATA et DiskFS

- Driver ATA PIO pour le disque IDE primaire master, avec IDENTIFY, LBA28, lecture/écriture de secteurs de 512 octets et cache flush.
- DiskFS v2 legacy avec superblock, 16 entrées à plat, deux slots de données et fichiers de 2048 octets maximum ; images v1 lisibles en lecture seule.
- DiskFS v3 opt-in avec `format v3 confirm` : 32 entrées arborescentes de 192 octets, dossiers, fichiers imbriqués et owner/group/mode persistants, avec un minimum de 182 secteurs.
- Chargement au boot sans écriture automatique, y compris pendant le replay ; CRC32, sequences, copies de secours et journals de métadonnées pour v2 et v3.
- Commandes shell `write`, `rm`, `mkdir`, `rmdir`, `chmod`, `format confirm`, `format v3 confirm`, `fsck` et `fsck repair confirm` (root et confirmation pour réparer).
- Tests QEMU complets : persistance v2/v3, arborescence et permissions, coupure avant commit, replay du journal et réparation `fsck` sur images RAW jetables.

### Étape 6 — BIOS Legacy et SATA/AHCI

- Détection PCI des contrôleurs de classe SATA/AHCI et activation du bus mastering.
- Driver AHCI avec buffers DMA alignés, IDENTIFY, READ/WRITE DMA EXT, timeouts et FLUSH CACHE.
- Couche de blocs commune qui utilise AHCI puis retombe sur ATA PIO si nécessaire.
- Backend disque visible sur la sortie série et VGA.
- Test QEMU AHCI complet avec persistance après redémarrage sur une image RAW jetable.
- Installateur BIOS testé sur image avec `make install-image` et `make test-install` ; validation sur tour physique encore nécessaire.

### Étape 7 — RAM au-delà de 4 Go

- Bitmap physique extensible jusqu’à 64 Go et conservation des entrées Multiboot2 disponibles.
- Mapping identité de la RAM haute avec pages 2 Mio et pages 4 Kio pour les bordures.
- Tables de pagination allouées sous 4 Go pour éviter les accès avant mapping.
- Auto-test d’une page réelle au-dessus de 4 Go et cible optionnelle `make test-high-memory` avec 4,5 Gio.
- Limite documentée : pas de RAM au-delà de 64 Go ni de mapping général des MMIO hauts.

### Étape 8 — NVMe 512 et 4 Kio

- Detection PCI NVMe, files admin et I/O, énumération de jusqu’à 16 namespaces et doorbells.
- Lectures/écritures DMA avec FUA et persistance validée après redémarrage QEMU.
- Émulation de huit secteurs de 512 octets par bloc natif de 4 Kio avec lecture-modification-écriture.
- Backend `nvme` sélectionné dans la couche de blocs après AHCI et avant ATA PIO.
- Commandes `nvme namespaces` et `nvme use <nsid>` pour sélectionner le namespace et remonter DiskFS.
- Tests `make test-nvme`, `make test-nvme-4k`, leurs variants de récupération et les tests à deux namespaces intégrés à `make test` avec des images RAW jetables.
- Un contrôleur NVMe déjà actif n’est pas réinitialisé automatiquement : la commande shell `nvme reset confirm` est nécessaire pour le réinitialiser et remonter DiskFS.
- Limites : un contrôleur et un namespace actifs à la fois, formats 512/4 Kio, BAR bas et reset du contrôleur après GRUB à valider prudemment sur matériel réel.

### Configurateur de premier boot

- Au premier boot, le shell invite à taper `setup`.
- Menu F1–F4 pour QWERTY/AZERTY, affichage VGA/serial, aide disque et sauvegarde.
- La disposition clavier est persistée dans `setup.conf` ; le choix d’affichage reste limité à la session pour éviter un écran noir au redémarrage.
- Le menu n’écrit aucun disque : l’installation reste effectuée par les scripts hôte.
- Voir [le guide du configurateur](docs/setup.md).

### Boot UEFI x86_64

- ISO UEFI avec GRUB Multiboot2 et framebuffer GOP `1024x768x32`.
- Image USB UEFI avec partition FAT32 EFI et `/EFI/BOOT/BOOTX64.EFI` autonome.
- Image UEFI installée sur une image RAW jetable avec `make install-uefi-media`.
- Commandes `make uefi`, `make uefi-usb`, `make install-uefi-media`, `make run-uefi`, `make test-uefi`, `make test-uefi-usb`, `make test-secure-boot` et `make test-install-uefi-media`.
- Tests validés sous QEMU/OVMF ; `make test-secure-boot` signe une copie avec une clé éphémère et vérifie aussi le refus de l’image non signée. L’image USB normale reste non signée ; Secure Boot de production et l’installation UEFI interne restent à faire.
- Voir [le guide UEFI](docs/uefi.md) pour la procédure live sur ta tour.

## Arborescence

```text
kernel/       entrée Multiboot2, allocateurs, scheduler, console, shell et noyau
drivers/      GDT, IDT, PIC, PIT, ATA PIO, PCI/AHCI/NVMe, couche de blocs, clavier/souris PS/2, VGA et framebuffer
docs/         architecture et concepts pédagogiques
fs/           RAMFS volatile et DiskFS persistant sur disque ATA
ui/           serveur graphique, fenêtres et terminal
boot/         configurations GRUB BIOS, texte et UEFI
scripts/      création des ISO/USB BIOS et UEFI, installateur et tests QEMU
Makefile      compilation, ISO, exécution et tests
```

## Compiler et exécuter

Sur Debian/Ubuntu :

```sh
sudo apt install build-essential grub-pc-bin grub-common grub-efi-amd64-bin xorriso mtools qemu-system-x86 ovmf openssl sbsigntool python3-virt-firmware python3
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

Pour essayer la persistance avec une image disque virtuelle jetable :

```sh
truncate -s 1M build/lumos-data.img
qemu-system-x86_64 -cdrom build/lumos-text.iso \
  -drive file=build/lumos-data.img,format=raw,if=ide -m 128M
```

Dans le shell, `format confirm` initialise cette image, puis `write hello.txt texte` conserve le fichier sur l’image. **Ne remplacez pas l’image par un disque physique : le formatage efface sa table DiskFS.** Voir [l’étape 5](docs/step-05-persistence.md).

Pour produire aussi l’image destinée à une clé USB de test live :

```sh
make usb
```

Cela crée `build/lumos-usb.img` sans écrire sur aucun périphérique. Voir [la procédure de test live BIOS](docs/live-usb-bios.md).

Pour produire une image disque BIOS installable et la tester dans QEMU :

```sh
make install-image
make test-install
```

Pour produire et tester les artefacts UEFI :

```sh
make uefi
make uefi-usb
make install-uefi-media
make test-uefi
make test-uefi-usb
make test-secure-boot
make test-install-uefi-media
```

Les cibles `install-image` et `install-uefi-media` créent `build/lumos-install.img` et `build/lumos-uefi-installed.img` sans écrire sur un périphérique physique. Le mode disque dédié des installateurs est documenté avec ses confirmations destructives dans [l’installateur BIOS](docs/install-bios.md) et [le guide UEFI](docs/uefi.md).

Les artefacts sont écrits dans `build/`, qui est ignoré par Git. Les configurations sont `boot/grub.cfg`, `boot/grub-text.cfg`, `boot/grub-uefi.cfg`, les noyaux de test `boot/grub-exception.cfg`, `boot/grub-process.cfg` et `boot/grub-recovery.cfg`.

## Tests

```sh
make test
make test-keyboard
make test-usb-hid
make test-usb-hub
make test-exceptions
make test-process
make test-process-recovery
make test-accounts
make test-persistence
make test-ahci
make test-nvme
make test-nvme-4k
make test-recovery
make test-nvme-recovery
make test-nvme-4k-recovery
make test-nvme-namespaces
make test-nvme-4k-namespaces
make test-atomic
make test-journal
make test-fsck
make test-v3
make test-v3-journal
make test-uefi
make test-uefi-usb
make test-secure-boot
make test-install-uefi-media
make test-install
make test-usb
make test-high-memory
make clean
```

`make test` démarre les ISO BIOS et UEFI, vérifie les auto-tests mémoire/paging/heap/RAMFS, le scheduler, le framebuffer, le mode VGA, le shell et l’initialisation graphique. Le test QEMU valide les commandes `echo`, `ls`, `cat /hello.txt`, `ps`, `meminfo`, `help` et `clear`, puis contrôle par capture PPM le déplacement d’une fenêtre avec la souris. `make test-keyboard` couvre en plus le configurateur `setup`, la bascule QWERTY/AZERTY, le mode serial only et la sauvegarde `setup.conf`. `make test-usb-hid` répète le scénario avec un clavier et une souris USB HID sur les ports racine UHCI, y compris les rapports USB réels de QEMU. `make test-usb-hub` valide la même chaîne à travers le hub USB automatique créé par QEMU. `make test-exceptions` utilise un noyau de test séparé pour provoquer une page fault et vérifier le rapport `KERNEL EXCEPTION` avec le vecteur, le code d’erreur, `CR2` et `RIP`. `make test-process` vérifie deux espaces d’adressage distincts puis observe une tâche en ring 3 avec un `CR3` privé via le moniteur QEMU. `make test-process-recovery` provoque quatre fautes utilisateur, vérifie trois redémarrages puis l’arrêt par watchdog, lit le core dump avec `coredump` et contrôle qu’`echo` répond encore. `make test-accounts` vérifie le login interactif sans affichage du mot de passe, les groupes multiples, `whoami`, `logout`, les permissions owner/group/other et leur application à RAMFS avec `write`, `rm`, `cat`, `chmod` et `ls -l` pour root, alice et guest. `make test-persistence` crée une image RAW jetable, formate DiskFS, écrit un fichier, redémarre QEMU et vérifie sa relecture. `make test-ahci` exécute le même scénario avec un contrôleur `ich9-ahci` et un disque SATA virtuel. `make test-nvme` le répète avec un namespace NVMe QEMU de 512 octets, et `make test-nvme-4k` avec un namespace natif de 4 Kio émulé en secteurs de 512 octets ; ces deux scénarios envoient `nvme reset confirm` après chaque boot. `make test-nvme-namespaces` et `make test-nvme-4k-namespaces` vérifient ensuite deux namespaces avec des données indépendantes. `make test-recovery` corrompt le superblock principal et vérifie la récupération depuis la copie de secours, avec des variants `make test-nvme-recovery` et `make test-nvme-4k-recovery`. `make test-atomic` simule une coupure avant commit et vérifie le retour à l’ancien slot DiskFS en restaurant aussi les anciens journals. `make test-journal` vérifie le replay d’une transaction commise sur ATA, AHCI, NVMe et NVMe 4 Kio, même après perte des copies principales. `make test-fsck` vérifie le contrôle en lecture seule, les confirmations, le refus pour `guest`, la réparation root et le contrôle OK après redémarrage sur les quatre backends. `make test-v3` vérifie la persistance des dossiers, fichiers imbriqués, chemins relatifs et owner/group/mode sur ATA, AHCI, NVMe et NVMe 4 Kio ; `make test-v3-journal` vérifie coupure avant commit, replay et réparation v3 sur ATA et NVMe 4 Kio. `make test-install` et `make test-usb` vérifient que les images installable et USB hybrides démarrent comme disque BIOS dans QEMU. `make test-uefi` et `make test-uefi-usb` vérifient l’ISO et la clé USB UEFI sous OVMF ; `make test-secure-boot` signe une copie avec une clé temporaire, active Secure Boot dans OVMF q35 et vérifie l’acceptation de l’image signée ainsi que le refus `Access Denied` de l’original non signé ; `make test-install-uefi-media` vérifie aussi l’image UEFI copiée sur une image RAW jetable. `make test-high-memory` est un test optionnel avec 4,5 Gio de RAM ; il vérifie `Paging: high memory access=1` et nécessite une machine hôte capable d’allouer cette quantité à QEMU.

Sorties principales attendues dans la série :

```text
Physical memory: self-test OK
Paging: self-test OK
Paging: high memory access=0
Heap: self-test OK, slab pages=3
RAMFS: self-test OK
Block backend: none
DiskFS: no formatted data disk; RAMFS only
IDT: breakpoint int3 handled
Interrupts: enabled, PIC masked, int3 returned
Scheduler: preemptive switch OK, switches=3
GUI: OK
Keyboard: ready
Lumos shell: RAMFS + DiskFS
lumos>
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
| 2 | Mémoire physique/virtuelle, heap, PIT/PIC, PS/2 et multitâche préemptif | Implémenté et testé dans QEMU ; APIC restant à faire |
| 3 | Shell interactif, commandes et système de fichiers en RAM | Implémenté et testé dans QEMU |
| 4 | Bureau graphique minimal, fenêtres, souris, terminal et horloge | Implémenté et testé dans QEMU |
| 5 | ATA PIO, DiskFS v2 legacy et DiskFS v3 arborescent avec journal/fsck | Implémenté et testé dans QEMU, y compris persistance, permissions, coupure, replay et réparation ; matériel réel restant à valider |
| 6 | BIOS Legacy/CSM, PCI, SATA/AHCI et installateur d’image | Implémenté et testé dans QEMU ; validation sur tour physique restant à faire |
| 7 | RAM au-delà de 4 Go jusqu’à 64 Go avec mapping haute | Implémenté et testé dans QEMU avec 4,5 Gio ; au-delà de 64 Go non supporté |
| 8 | Backend NVMe 512/4 Kio avec files, DMA, FUA et plusieurs namespaces | Implémenté et testé dans QEMU avec deux namespaces ; USB/SD, autres formats et test physique restant à faire |
| 9 | ISO et image USB UEFI x86_64 avec GRUB et GOP | Testé sous QEMU/OVMF, y compris Secure Boot de test avec clé éphémère ; signature de production, installation UEFI interne et test physique restant à faire |
| 10 | Configurateur de premier boot QWERTY/AZERTY et affichage | Implémenté et testé dans QEMU ; persistance disque du clavier à valider sur matériel réel |
| 11 | Framework bus/appareils/drivers, PCI et USB HID UHCI | Implémenté et testé dans QEMU sur ports racine et hubs synchrones ; hotplug, xHCI et matériel réel restant à faire |
| 12 | Permissions owner/group/mode des fichiers et dossiers RAMFS | Implémenté et testé avec root/alice/guest ; persistance v3 validée, liens symboliques restant à faire |

## Limites volontaires des étapes 2 à 8

- BIOS et UEFI x86_64 sont testés sous QEMU ; le Secure Boot de test avec clé éphémère est couvert, mais la signature de production, le SMP et l’installateur UEFI sur disque interne ne sont pas pris en charge. L’utilisation sur une tour physique reste à valider.
- L’allocateur physique et les mappings de la RAM sont limités à 64 GiB ; les adresses au-delà et les MMIO hauts ne sont pas couverts.
- Les grandes pages de 2 MiB existantes ne sont pas encore divisées en pages 4 Kio ; le mapping 4 Kio est testé sur une adresse libre.
- Le timer utilise le PIT et le PIC, pas l’APIC. Le clavier gère le scancode set 1, QWERTY/AZERTY, Shift et F1–F4, pas encore tous les modificateurs ou le pavé numérique. Le choix d’affichage de `setup` reste limité à la session et n’est pas sauvegardé.
- Le driver USB est limité à UHCI, aux ports racine et aux hubs énumérés synchrone au boot (8 ports, profondeur 2) avec les interfaces HID boot clavier/souris ; xHCI/OHCI/EHCI, le hotplug et USB mass storage ne sont pas implémentés. Voir [le framework de drivers](docs/driver-framework.md).
- Le scheduler est volontairement minimal : round-robin, pas de files de priorité, de synchronisation ou de protection mémoire par tâche.
- Le RAMFS est arborescent et volatile par défaut : 16 fichiers et 16 dossiers, chemins de 127 caractères maximum, pas de liens. Avec `format v3 confirm`, son arborescence et ses owner/group/mode sont persistants dans DiskFS v3 ; DiskFS v2 reste à plat et ne synchronise que les fichiers racine. DiskFS v3 stocke 32 entrées de 192 octets et nécessite 182 secteurs ; les deux formats ont des journals de métadonnées, mais les contenus ne sont pas journalisés individuellement et n’ont pas de checksum propre.
- Les backends disque sont ATA PIO primaire master, un port AHCI et NVMe jusqu’à 16 namespaces énumérés, un actif à la fois (512 octets natifs, 4 Kio émulé) ; autres formats, BAR haut, NCQ et USB/SD restent à faire. DiskFS reste réservé à un disque de données dédié.
- Le bureau graphique est minimal : pas de composition, de redimensionnement ou de gestion avancée des fenêtres.
- L’horloge graphique affiche l’uptime PIT, pas une heure temps réel ; la résolution minimale acceptée est 800×600.
- Pas de curseur matériel.

## Documentation

- [Architecture](docs/architecture.md)
- [Systèmes de fichiers et permissions RAMFS](fs/README.md)
- [Concepts de l’étape 1](docs/step-01-boot.md)
- [Concepts de l’étape 2](docs/step-02-foundations.md)
- [Concepts de l’étape 3](docs/step-03-shell.md)
- [Concepts de l’étape 4](docs/step-04-graphical.md)
- [Configurateur de premier boot](docs/setup.md)
- [Framework de drivers et USB HID](docs/driver-framework.md)
- [Concepts de l’étape 5 et persistance ATA](docs/step-05-persistence.md)
- [Chemin BIOS Legacy et SATA/AHCI](docs/step-06-bios-ahci.md)
- [Installateur BIOS et validation matérielle](docs/install-bios.md)
- [Boot UEFI x86_64 et clé USB UEFI](docs/uefi.md)
- [Procédure de test live USB/CD sur tour BIOS](docs/live-usb-bios.md)
- [RAM au-delà de 4 Go](docs/step-07-high-memory.md)
- [Backend NVMe 512/4 Kio](docs/step-08-nvme.md)
- [Spécification Multiboot2](https://www.gnu.org/software/grub/manual/multiboot2/multiboot.html)
- [Manual GRUB](https://www.gnu.org/software/grub/manual/grub/grub.html)
