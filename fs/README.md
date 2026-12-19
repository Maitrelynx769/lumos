# Système de fichiers en RAM

`ramfs.c` fournit un système de fichiers simple et volatile : un répertoire racine de 16 fichiers au maximum, des noms courts et des contenus alloués dans le heap du noyau.

L’API permet de créer ou remplacer un fichier, de le lire, de le lister et de le supprimer. Les chemins `hello.txt` et `/hello.txt` désignent le même fichier. Le shell utilise cette API pour `ls` et `cat`.

Le système ne gère pas encore les sous-répertoires, les permissions ou la persistance sur disque. Voir [les concepts de l’étape 3](../docs/step-03-shell.md).
