# Interface graphique

`server.c` implémente un bureau minimal avec deux fenêtres, une barre des tâches et un curseur souris. `terminal.c` maintient le buffer texte utilisé par la console du shell.

La souris PS/2 est gérée dans `drivers/mouse.c` et reliée à l’IRQ12. Les fenêtres peuvent être déplacées par leur barre de titre, fermées avec **X** et rouvertes depuis la barre des tâches. L’horloge affiche l’uptime basé sur le PIT.

Voir [les concepts de l’étape 4](../docs/step-04-graphical.md).
