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
    +----> ls / cat
                    |
                    v
               fs/ramfs.c
```

La console écrit chaque caractère sur le VGA et sur la série. Cela permet de tester le shell avec QEMU en mode headless, sans dépendre de l’affichage graphique.

## 2. RAMFS

`fs/ramfs.c` implémente un système de fichiers à plat dans la RAM :

- 16 fichiers au maximum ;
- nom de 31 caractères maximum ;
- contenu alloué avec `kmalloc` ;
- création, remplacement, lecture, listage et suppression par l’API ;
- chemins acceptés avec ou sans `/` initial, par exemple `hello.txt` et `/hello.txt`.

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

Le remplacement alloue d’abord la nouvelle copie : si l’allocation échoue, l’ancien fichier reste intact. La suppression libère le contenu avec `kfree`. L’auto-test crée un fichier, le lit, le remplace, puis le supprime et vérifie qu’il n’est plus accessible.

Ce RAMFS de l’étape 3 est volontairement simple : pas de sous-répertoires ni de journalisation. Les permissions owner/group/mode des fichiers ont été ajoutées ultérieurement dans RAMFS ; voir [le guide des systèmes de fichiers](../fs/README.md). La persistance ATA testée sous QEMU est ajoutée dans [l’étape 5](step-05-persistence.md).

## 3. Commandes du shell

| Commande | Effet |
|---|---|
| `help` | affiche la liste des commandes |
| `clear` | efface le VGA et envoie la séquence d’effacement ANSI sur la série |
| `echo <text>` | affiche le texte fourni |
| `ps` | affiche les contextes du noyau, leur état et leur nombre d’exécutions |
| `meminfo` | affiche pages libres, octets libres, pages de slab et ticks |
| `cat <file>` | affiche le contenu d’un fichier RAMFS |
| `ls` | liste les fichiers racine avec leur taille |

Le shell dispose d’une ligne de 128 caractères, d’un prompt `lumos> ` et d’un effacement avec `Retour arrière`. Les commandes sont en minuscules. Les tâches affichées par `ps` sont les contextes du noyau actuels, pas encore des processus utilisateurs isolés.

## 4. Tests

```sh
make test
make test-keyboard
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

Les tests de boot vérifient aussi `RAMFS: self-test OK` et la présence du prompt `lumos> ` dans les variants BIOS et UEFI.

**Affichage :** le shell interactif est validé sur le variant texte VGA. Depuis l’étape 4, le variant graphique affiche aussi ce terminal dans une fenêtre ; voir [les concepts graphiques](step-04-graphical.md).
