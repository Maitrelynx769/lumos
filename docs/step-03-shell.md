# Étape 3 — shell et système de fichiers en RAM

L’étape 3 ajoute une interface interactive au noyau et un petit système de fichiers en mémoire. Le shell est disponible sur la console VGA et sur la sortie série COM1.

## 1. Vue d’ensemble

```text
Clavier PS/2
    |
    | IRQ1 + scancode set 1
    v
keyboard_getchar()
    |
    v
shell_run() : édition de la ligne
    |
    | Entrée -> shell_execute()
    |
    +----> help / clear / echo
    +----> ps / meminfo
    +----> ls / cat / mkdir / cd / pwd / rmdir
                    |
                    v
               fs/ramfs.c
```

La console écrit chaque caractère sur le VGA et sur la série. Cela permet de tester le shell avec QEMU en mode headless, sans dépendre de l’affichage graphique.

## 2. RAMFS

`fs/ramfs.c` implémente un système de fichiers arborescent et volatile dans la RAM :

- 16 fichiers et 16 dossiers au maximum, hors racine ;
- nom de 31 caractères maximum et chemin canonique de 127 caractères maximum ;
- contenu alloué avec `kmalloc` ;
- création, remplacement, lecture, listage et suppression par l’API ;
- dossiers créés avec `mkdir`, suppression des dossiers vides avec `rmdir` ;
- chemins absolus et relatifs, normalisation de `.`, `..`, des slashes répétés et du slash final ;
- répertoire courant partagé par les commandes du shell.

Le répertoire racine contient initialement :

```text
hello.txt   Hello from Lumos!
readme.txt  description du RAMFS et des commandes
motd.txt    message de la troisième étape
```

```text
ramfs_write_file("note.txt", data, size)
        |
        | allocation d’une copie du contenu
        | création ou remplacement de l’entrée
        v
ramfs_read_file("/note.txt", &info)
        |
        | info.name, info.data, info.size
        v
console_write(info.data, info.size)
```

Le remplacement alloue d’abord la nouvelle copie : si l’allocation échoue, l’ancien fichier reste intact. La suppression libère le contenu avec `kfree`. L’auto-test crée un fichier et un dossier, vérifie les chemins relatifs et absolus, le listage, puis supprime les entrées et vérifie qu’elles ne sont plus accessibles.

La racine est `root:users 0775`, les nouveaux dossiers sont `0755` et les nouveaux fichiers `0644`. Sans DiskFS v3, les permissions et l’arborescence sont volatiles. DiskFS v2 reste à plat : seuls les fichiers racine sont persistants. Avec `format v3 confirm`, DiskFS v3 persiste l’arborescence, les fichiers imbriqués et leurs owner/group/mode. Voir [le guide des systèmes de fichiers](../fs/README.md) pour les permissions et les limites exactes. La persistance ATA testée sous QEMU est ajoutée dans [l’étape 5](step-05-persistence.md).

## 3. Commandes du shell

| Commande | Effet |
|---|---|
| `help` | affiche la liste des commandes |
| `clear` | efface le VGA et envoie la séquence d’effacement ANSI sur la série |
| `echo <text>` | affiche le texte fourni |
| `ps` | affiche les contextes du noyau, leur état et leur nombre d’exécutions |
| `meminfo` | affiche pages libres, octets libres, pages de slab et ticks |
| `cat <file>` | affiche le contenu d’un fichier RAMFS |
| `ls [-l] [chemin]` | liste un dossier, avec tailles ou métadonnées |
| `mkdir <dossier>` | crée un dossier RAMFS |
| `cd <dossier>` | change le répertoire courant RAMFS |
| `pwd` | affiche le répertoire courant |
| `rmdir <dossier>` | supprime un dossier RAMFS vide |

Le shell dispose d’une ligne de 128 caractères, d’un prompt `lumos> ` et d’un effacement avec `Retour arrière`. Les commandes sont en minuscules. Les tâches affichées par `ps` sont les contextes du noyau actuels, pas encore des processus utilisateurs isolés.

## 4. Tests

```sh
make test
make test-keyboard
make test-accounts
```

Le test clavier pilote QEMU avec `sendkey` et vérifie :

```text
echo ab       -> ab
ls            -> hello.txt, readme.txt, motd.txt
cat /hello.txt -> Hello from Lumos!
ps            -> RUNNING
meminfo       -> Free pages:
help          -> clear
clear         -> séquence ANSI d’effacement
```

Le test de comptes couvre en plus les dossiers, les chemins relatifs et absolus, `.` et `..`, `mkdir`, `cd`, `pwd`, `rmdir`, le listing par dossier et les permissions root/alice/guest. Les tests de boot vérifient aussi `RAMFS: self-test OK` et la présence du prompt `lumos> ` dans les variants BIOS et UEFI.

**Affichage :** le shell interactif est validé sur le variant texte VGA. Depuis l’étape 4, le variant graphique affiche aussi ce terminal dans une fenêtre ; voir [les concepts graphiques](step-04-graphical.md).
