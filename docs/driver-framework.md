# Framework de drivers et USB HID

Cette étape ajoute une petite infrastructure commune pour les bus, les périphériques et les drivers, puis un premier driver USB HID.

## Architecture

- `drivers/driver.c` maintient les registres de bus, de périphériques et de drivers. L’enregistrement d’un périphérique tente immédiatement les drivers compatibles ; `driver_rescan()` demande ensuite à chaque bus de réénumérer.
- `drivers/pci.c` lit la configuration PCI via les ports `0xCF8`/`0xCFC` et signale les fonctions découvertes sur le bus 0.
- `drivers/usb.c` effectue l’énumération de base : descripteur de périphérique, adresse, configuration, interfaces HID et hub, puis énumération synchrone des ports descendants des hubs.
- `drivers/uhci.c` implémente le contrôleur UHCI avec une frame list, un QH et des TD en polling. Il reset les deux ports racine, active le bus mastering PCI et fournit les opérations de contrôle et interrupt IN à la couche USB.
- `drivers/usb_hid.c` lie les interfaces boot keyboard (protocol 1) et boot mouse (protocol 2). Le shell et le menu `setup` interrogent ces endpoints et transmettent les rapports aux drivers PS/2 existants via des chemins USB dédiés.

Le clavier USB convertit les usages HID en scancodes set 1, suit les états press/release et gère Shift. La souris USB accepte les rapports boot de trois ou quatre octets, utilise les deux premiers deltas signés et conserve les boutons. Les auto-tests synthétiques couvrent ces conversions sans périphérique physique.

## Test QEMU

```sh
make test-usb-hid
```

Le test démarre QEMU avec un contrôleur PIIX3 UHCI et deux périphériques connectés directement aux ports racine :

```sh
-device usb-kbd,bus=usb-bus.0,port=1 \
-device usb-mouse,bus=usb-bus.0,port=2
```

Il vérifie `USB HID: bound=2`, les auto-tests synthétiques, la frappe au shell, le déplacement et le clic de la souris dans le bureau, puis le menu `setup` avec F1–F4. Le test PS/2 existant reste exécuté séparément avec `make test-keyboard`.

```sh
make test-usb-hub
```

Ce second scénario utilise `-usb -device usb-kbd -device usb-mouse` sans ports explicites. QEMU crée alors un hub et place la souris derrière lui ; le test vérifie la même frappe, souris GUI et navigation `setup` à travers cette topologie.

## Limites de cette étape

- UHCI uniquement : xHCI, OHCI et EHCI ne sont pas implémentés.
- Énumération synchrone au boot de hubs jusqu’à 8 ports et une profondeur maximale de 2, avec jusqu’à 8 périphériques USB ; pas de hotplug. QEMU peut créer automatiquement un hub, désormais pris en charge par `make test-usb-hub`.
- Pas de hotplug, de gestion d’alimentation USB, de endpoints isochrones ou de USB mass storage.
- Les buffers DMA statiques sont identity-mappés sous 4 Gio ; pas de IOMMU ni de traduction d’adresses physiques pour des buffers hauts.
- Les transferts sont en polling, sans interruption UHCI ni ordonnanceur asynchrone.
- Les tests valident QEMU, pas un clavier/souris ou un contrôleur physique. Le low-speed derrière un hub et le matériel physique restent à valider.
- Les permissions de comptes ne sont pas encore appliquées à ces périphériques ; cette intégration appartient au travail filesystem/permissions.
