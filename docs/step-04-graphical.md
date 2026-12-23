# Étape 4 — bureau graphique minimal

L’étape 4 remplace la démo statique par un petit bureau graphique. Il contient un terminal interactif, une horloge, deux fenêtres et un curseur souris.

## 1. Architecture

```text
Framebuffer RGB 32 bits
    |
    v
ui/server.c : rendu du bureau
    |
    +----> fenêtres Terminal et Clock
    +----> barre des tâches
    +----> curseur souris
    |
    +----> ui/terminal.c : buffer texte du shell
    +----> drivers/mouse.c : état de la souris
```

Le shell ne duplique pas son logique dans le serveur graphique. `console_putc` écrit sur le VGA, la série et, lorsqu’il est initialisé, dans le buffer de `ui/terminal.c`. Le serveur dessine ensuite ce buffer dans la fenêtre Terminal. Le clavier PS/2 reste donc la seule entrée du shell, y compris dans le variant graphique.

## 2. Souris PS/2

Le driver utilise le port auxiliaire du contrôleur PS/2 :

```text
0xA8 : activer le port auxiliaire
0x20 : lire le command byte
0x60 : écrire le command byte (IRQ12 activée)
0xD4 + commande : envoyer une commande à la souris
0xF6 : paramètres par défaut
0xF4 : activer le reporting
```

La souris utilise des paquets de trois octets :

```text
octet 0 : drapeaux, débordements et boutons
octet 1 : déplacement X signé
octet 2 : déplacement Y signé (inversé pour l’affichage)
```

L’IRQ12 est reliée au vecteur 44 de l’IDT. Le driver synchronise les paquets, ignore les mouvements en cas de débordement, borne le curseur à l’écran et conserve l’état des boutons. Un auto-test vérifie les déplacements signés, les boutons et les débordements avant l’initialisation matérielle.

## 3. Fenêtres et curseur

Le bureau contient :

- une fenêtre **Terminal** avec le shell et le RAMFS ;
- une fenêtre **Clock** avec le temps écoulé depuis le boot ;
- une barre supérieure et une barre des tâches.

Contrôles :

- déplacer la souris déplace le curseur ;
- cliquer et glisser une barre de titre déplace la fenêtre ;
- cliquer sur **X** ferme la fenêtre ;
- cliquer sur **TERMINAL** ou **CLOCK** dans la barre des tâches rouvre et met la fenêtre au premier plan.

Les positions sont bornées pour garder les fenêtres à l’écran. Le rendu est limité à une mise à jour toutes les cinq ticks du PIT, soit environ 50 ms, pour éviter de repeindre en permanence les 1024×768 pixels.

## 4. Terminal et horloge

Le buffer terminal contient 48 colonnes sur 12 lignes. Il gère les retours à la ligne, le retour arrière et le défilement. Les glyphes minuscules et la ponctuation ont été ajoutés au driver framebuffer pour afficher fidèlement les commandes.

L’horloge utilise `timer_ticks() / 100` : elle affiche donc l’**uptime** au format `HH:MM:SS`, pas l’heure locale ou une horloge temps réel.

## 5. Tests

```sh
make test
make test-keyboard
```

Le test QEMU vérifie :

- `GUI: OK` et l’initialisation de la souris ;
- les commandes du shell sur la série ;
- le déplacement d’une fenêtre avec `mouse_move` et `mouse_button` ;
- le contenu d’une capture PPM pour confirmer le glissement.

Les captures QEMU ont également été inspectées pour le rendu initial, la fermeture et la réouverture via la barre des tâches.

## 6. Limites

- Bureau minimal : pas de composition, transparence, redimensionnement ou gestion avancée des fenêtres.
- Curseur logiciel dessiné dans le framebuffer, pas curseur matériel.
- Horloge basée sur l’uptime PIT, pas sur une RTC.
- Résolution minimale acceptée : 800×600 ; la configuration demandée est 1024×768.
- Pas de Secure Boot de production, de SMP ou de protection mémoire entre les applications à cette étape. Le boot UEFI GOP et le test Secure Boot QEMU sont documentés dans [le guide UEFI](uefi.md).

## 7. Fallback texte

Le variant graphique déclare aussi la prise en charge EGA texte dans son header Multiboot2. Si le bootloader fournit une console EGA texte au lieu d’un framebuffer RGB compatible, le noyau utilise la console VGA texte au lieu d’initialiser le bureau graphique. Si le firmware ne fournit aucune console utilisable, seule la sortie série permet de diagnostiquer le boot ; ce fallback ne garantit pas le boot UEFI sur un firmware ancien.
