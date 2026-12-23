#include "setup.h"
#include "console.h"
#include "../drivers/keyboard.h"
#include "../drivers/usb_hid.h"
#include "../fs/diskfs.h"
#include "../fs/ramfs.h"
#include "../ui/server.h"

static void print_menu(void) {
    console_puts("\nLumos setup\n");
    console_puts("F1: keyboard layout = ");
    console_puts(keyboard_layout_name());
    console_putc('\n');
    console_puts("F2: console display = ");
    console_puts(console_display_enabled() ? "VGA + serial" : "serial only");
    console_puts(" (this session)\n");
    console_puts("F3: disk installation help\n");
    console_puts("F4: save keyboard layout and continue\n");
    console_puts("Choose F1-F4 or 1-4 + Enter: ");
}

static int read_choice(void) {
    int digit = 0;
    for (;;) {
        usb_hid_poll();
        ui_server_poll();
        int character = keyboard_getchar();
        if (character < 0) {
            __asm__ volatile("hlt");
            continue;
        }
        if (character >= 1 && character <= 4) {
            return character;
        }
        if (character == '\b') {
            if (digit != 0) {
                digit = 0;
                console_puts("\b \b");
            }
            continue;
        }
        if (character >= '1' && character <= '4' && digit == 0) {
            digit = character - '0';
            console_putc((char)character);
            continue;
        }
        if (character == '\n' || character == '\r') {
            console_putc('\n');
            if (digit >= 1 && digit <= 4) {
                return digit;
            }
            digit = 0;
        }
    }
}

static void save_configuration(void) {
    uint8_t value = 0;
    if (keyboard_get_layout() == KEYBOARD_LAYOUT_AZERTY) {
        value |= 1;
    }
    if (ramfs_write_file("/setup.conf", &value, 1) != 0) {
        console_puts("Setup: unable to save configuration in RAM\n");
        return;
    }
    if (diskfs_is_active() && !diskfs_is_read_only()) {
        if (diskfs_save_file("/setup.conf", &value, 1) != 0) {
            console_puts("Setup: saved in RAM only; disk error\n");
            return;
        }
    }
    console_puts("Setup saved\n");
}

static void show_disk_help(void) {
    console_puts("Disk installation is performed by host tools; this menu never writes a disk.\n");
    console_puts("BIOS: ./scripts/install-bios.sh\n");
    console_puts("UEFI USB: ./scripts/install-uefi-usb.sh\n");
    console_puts("Use a dedicated disk, a backup and explicit confirmation.\n");
}

void setup_run(void) {
    for (;;) {
        print_menu();
        int choice = read_choice();
        if (choice == 1) {
            keyboard_set_layout(keyboard_get_layout() == KEYBOARD_LAYOUT_QWERTY
                                    ? KEYBOARD_LAYOUT_AZERTY
                                    : KEYBOARD_LAYOUT_QWERTY);
            console_puts("Keyboard layout: ");
            console_puts(keyboard_layout_name());
            console_putc('\n');
        } else if (choice == 2) {
            int enabled = !console_display_enabled();
            console_set_display_enabled(enabled);
            console_puts(enabled ? "Console display: VGA + serial\n"
                                 : "Console display: serial only\n");
        } else if (choice == 3) {
            show_disk_help();
        } else if (choice == 4) {
            save_configuration();
            return;
        }
    }
}

void setup_load_config(void) {
    struct ramfs_file_info info;
    console_set_display_enabled(1);
    if (ramfs_read_file("/setup.conf", &info) == 0 && info.size == 1 && info.data != 0) {
        uint8_t value = info.data[0];
        keyboard_set_layout((value & 1) != 0 ? KEYBOARD_LAYOUT_AZERTY : KEYBOARD_LAYOUT_QWERTY);
        return;
    }
    console_puts("First boot: type 'setup' for display, keyboard and disk installation help.\n");
}
