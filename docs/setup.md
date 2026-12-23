# Configurateur de premier boot

Au premier démarrage, Lumos affiche :

```text
First boot: type 'setup' for display, keyboard and disk installation help.
```

Le shell reste utilisable. Tape `setup` pour ouvrir le menu, puis `help` pour revenir à la liste des commandes.

## Menu

- **F1** bascule entre QWERTY et AZERTY.
- **F2** bascule entre `VGA + serial` et `serial only` pour la session en cours.
- **F3** affiche l’aide sur l’installation disque côté hôte.
- **F4** sauvegarde la disposition clavier et quitte le menu.

Les touches **1 à 4 suivies de Entrée** sont aussi acceptées. Les touches F1–F4 restent toutefois plus simples avec un clavier AZERTY.

Le réglage d’affichage est volontairement **non persisté** : chaque boot réactive VGA et la sortie série. Cela évite de sauvegarder `serial only` puis de se retrouver avec un écran noir au redémarrage. Pour récupérer une session en mode serial only, utilise la sortie série (`make run-headless`), tape `setup`, puis F2 pour réactiver l’affichage et F4 pour quitter.

Seule la disposition clavier est enregistrée dans `setup.conf` (bit 0 = AZERTY). Le fichier est écrit dans le RAMFS et, si DiskFS est actif et inscriptible, sur le disque de données. Sans DiskFS inscriptible, il reste en RAM et est perdu au redémarrage.

## Installation disque

Le menu n’écrit jamais sur un disque. L’installation est effectuée par les outils de l’hôte :

- BIOS : `scripts/install-bios.sh` ;
- image USB UEFI : `scripts/install-uefi-usb.sh`.

Utilise une image jetable pour les tests. Pour un périphérique physique, fais une sauvegarde, identifie le disque avec `lsblk`, démonte ses partitions et utilise la confirmation destructive explicite du script. Ne sélectionne jamais le disque interne de la tour pour un test live.

L’installation UEFI sur le disque interne, Secure Boot de production et la validation sur tour physique ne sont pas implémentés ou validés. Le test Secure Boot QEMU avec clé éphémère est documenté dans [le guide UEFI](uefi.md).
