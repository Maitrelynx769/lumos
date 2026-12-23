#include "shell.h"
#include "console.h"
#include "core_dump.h"
#include "accounts.h"
#include "heap.h"
#include "libc.h"
#include "physical_memory.h"
#include "scheduler.h"
#include "setup.h"
#include "../drivers/keyboard.h"
#include "../drivers/usb_hid.h"
#include "../drivers/nvme.h"
#include "../drivers/timer.h"
#include "../fs/ramfs.h"
#include "../fs/diskfs.h"
#include "../ui/server.h"

#define SHELL_LINE_MAX 128
#define SHELL_PROMPT "lumos> "

static int login_state;
static size_t login_input_length;
static char login_username[ACCOUNT_NAME_MAX];
static char login_password[ACCOUNT_PASSWORD_MAX + 1];

static char *skip_spaces(char *string) {
    while (*string == ' ' || *string == '\t') {
        ++string;
    }
    return string;
}

static void trim_trailing(char *string) {
    size_t length = strlen(string);
    while (length > 0 && (string[length - 1] == ' ' || string[length - 1] == '\t')) {
        string[--length] = '\0';
    }
}

static void print_help(void) {
    console_puts(
        "Commands:\n"
        "  help           show this help\n"
        "  clear          clear the screen\n"
        "  echo <text>    print text\n"
        "  ps             list kernel tasks\n"
        "  coredump       show last process fault\n"
        "  login          log in with username and password\n"
        "  logout         return to the guest account\n"
        "  whoami         show current user and IDs\n"
        "  groups         list current groups\n"
        "  meminfo        show memory information\n"
        "  setup          configure display, keyboard and disk installation help\n"
        "  cat <file>     print a RAMFS file\n"
        "  ls [-l] [path] list a directory, with metadata\n"
        "  mkdir <dir>    create a RAMFS directory\n"
        "  cd <dir>       change the RAMFS working directory\n"
        "  pwd            print the RAMFS working directory\n"
        "  rmdir <dir>    remove an empty RAMFS directory\n"
        "  chmod <path> <mode>  change mode (octal, root or owner)\n"
        "  write <file> <text>  write a file (2048 bytes max)\n"
        "  rm <file>      remove a file\n"
        "  nvme reset confirm  reset active NVMe controller and mount DiskFS\n"
        "  nvme namespaces     list NVMe namespaces\n"
        "  nvme use <nsid>     select namespace and mount DiskFS\n"
        "  fsck           check DiskFS metadata without writing\n"
        "  fsck repair confirm  repair DiskFS metadata as root\n"
        "  format confirm erase and format the data disk as v2\n"
        "  format v3 confirm  format the data disk as hierarchical v3\n");
}

static void print_tasks(void) {
    console_puts("ID  STATE   RUNS\n");
    for (size_t index = 0; index < scheduler_task_count(); ++index) {
        console_print_decimal(index);
        console_puts("  ");
        console_puts(scheduler_task_is_running(index) ? "RUNNING" :
                     scheduler_task_is_zombie(index) ? "ZOMBIE" : "READY");
        console_putc(' ');
        console_print_decimal(scheduler_task_runs(index));
        console_putc('\n');
    }
}

static void print_hex_value(uint64_t value) {
    char buffer[17];
    print_hexadecimal(buffer, value);
    console_puts(buffer);
}

static void print_core_dump(void) {
    struct core_dump_entry entry;
    console_puts("Fault count: ");
    console_print_decimal(core_dump_count());
    console_putc('\n');
    if (core_dump_last(&entry) != 0) {
        console_puts("coredump: no fault recorded\n");
        return;
    }
    console_puts("vector=");
    console_print_decimal(entry.vector);
    console_puts(" error=0x");
    print_hex_value(entry.error_code);
    console_puts(" CR2=0x");
    print_hex_value(entry.cr2);
    console_puts(" RIP=0x");
    print_hex_value(entry.rip);
    console_puts(" RSP=0x");
    print_hex_value(entry.rsp);
    console_puts(" process=");
    console_print_decimal(entry.process_id);
    console_puts(" restarts=");
    console_print_decimal(entry.restart_count);
    console_putc('\n');
}

static void print_whoami(void) {
    console_puts(accounts_current_name());
    console_puts(" (uid=");
    console_print_decimal(accounts_current_uid());
    console_puts(", gid=");
    console_print_decimal(accounts_current_gid());
    console_puts(")\n");
}

static void print_groups(void) {
    uint32_t gids[8];
    size_t count = accounts_current_groups(gids, 8);
    if (count == 0) {
        console_puts("(none)\n");
        return;
    }
    for (size_t index = 0; index < count && index < 8; ++index) {
        if (index != 0) {
            console_putc(' ');
        }
        console_puts(accounts_group_name(gids[index]));
    }
    console_putc('\n');
}

static void print_meminfo(void) {
    uint64_t free_pages = physical_free_page_count();
    console_puts("Physical address space: 4 GiB\n");
    console_puts("Free pages: ");
    console_print_decimal(free_pages);
    console_putc('\n');
    console_puts("Free bytes: ");
    console_print_decimal(free_pages * PHYSICAL_PAGE_SIZE);
    console_putc('\n');
    console_puts("Heap slab pages: ");
    console_print_decimal(heap_allocated_page_count());
    console_putc('\n');
    console_puts("Timer ticks: ");
    console_print_decimal(timer_ticks());
    console_putc('\n');
}

static void print_mode(uint16_t mode) {
    char text[5];
    text[4] = '\0';
    for (int index = 3; index >= 0; --index) {
        text[index] = (char)('0' + (mode & 7));
        mode >>= 3;
    }
    console_puts(text);
}

static void list_files(int detailed, const char *path) {
    size_t count;
    int status = ramfs_list_count(path, &count);
    if (status == RAMFS_PERMISSION_DENIED) {
        console_puts("ls: permission denied\n");
        return;
    }
    if (status != 0) {
        console_puts("ls: directory not found\n");
        return;
    }
    if (count == 0) {
        console_puts("(empty)\n");
        return;
    }
    for (size_t index = 0; index < count; ++index) {
        struct ramfs_file_info info;
        if (ramfs_list_get(path, index, &info) != 0) {
            continue;
        }
        if (detailed) {
            print_mode(info.mode);
            console_putc(' ');
            console_print_decimal(info.owner_uid);
            console_putc(' ');
            console_print_decimal(info.owner_gid);
            console_putc(' ');
        }
        console_puts(info.name);
        if (info.is_directory) {
            console_putc('/');
        } else if (!detailed) {
            console_putc(' ');
            console_print_decimal(info.size);
            console_puts(" bytes");
        }
        console_putc('\n');
    }
}

static void list_command(char *args) {
    int detailed = 0;
    char *path = args;
    if (strcmp(args, "-l") == 0) {
        detailed = 1;
        path = args + strlen(args);
    } else if (args[0] == '-' && args[1] == 'l' &&
               (args[2] == ' ' || args[2] == '\t')) {
        detailed = 1;
        path = skip_spaces(args + 2);
    }
    if (*path == '\0') {
        path = ".";
    }
    list_files(detailed, path);
}

static void make_directory_command(const char *path) {
    if (*path == '\0') {
        console_puts("usage: mkdir <dir>\n");
        return;
    }
    int v3 = diskfs_version() == DISKFS_VERSION_V3;
    char disk_path[RAMFS_PATH_MAX];
    if (v3 && ramfs_canonical_path(path, disk_path, sizeof(disk_path)) != 0) {
        console_puts("mkdir: invalid path\n");
        return;
    }
    int status = ramfs_make_directory(path);
    if (status == RAMFS_PERMISSION_DENIED) {
        console_puts("mkdir: permission denied\n");
    } else if (status != 0) {
        console_puts("mkdir: invalid path or RAMFS error\n");
    } else if (v3 && diskfs_make_directory(disk_path) != 0) {
        console_puts("mkdir: disk error; directory is only in RAM\n");
    } else {
        console_puts("created directory\n");
    }
}

static void change_directory_command(const char *path) {
    if (*path == '\0') {
        console_puts("usage: cd <dir>\n");
        return;
    }
    int status = ramfs_change_directory(path);
    if (status == RAMFS_PERMISSION_DENIED) {
        console_puts("cd: permission denied\n");
    } else if (status != 0) {
        console_puts("cd: directory not found\n");
    }
}

static void print_working_directory(void) {
    const char *path = ramfs_current_directory();
    console_puts(path == 0 ? "/" : path);
    console_putc('\n');
}

static void remove_directory_command(const char *path) {
    if (*path == '\0') {
        console_puts("usage: rmdir <dir>\n");
        return;
    }
    int v3 = diskfs_version() == DISKFS_VERSION_V3;
    char disk_path[RAMFS_PATH_MAX];
    if (v3 && ramfs_canonical_path(path, disk_path, sizeof(disk_path)) != 0) {
        console_puts("rmdir: invalid path\n");
        return;
    }
    int status = ramfs_remove_directory(path);
    if (status == RAMFS_PERMISSION_DENIED) {
        console_puts("rmdir: permission denied\n");
    } else if (status != 0) {
        console_puts("rmdir: directory not found or not empty\n");
    } else if (v3 && diskfs_remove_directory(disk_path) != 0) {
        console_puts("rmdir: disk error; directory is only removed in RAM\n");
    } else {
        console_puts("removed directory\n");
    }
}

static void print_file(const char *path) {
    struct ramfs_file_info info;
    int status = ramfs_read_file(path, &info);
    if (status != 0) {
        if (status == RAMFS_PERMISSION_DENIED) {
            console_puts("cat: permission denied\n");
        } else {
            console_puts("cat: file not found\n");
        }
        return;
    }
    console_write(info.data, info.size);
    if (info.size == 0 || info.data[info.size - 1] != '\n') {
        console_putc('\n');
    }
}

static void write_file_command(char *args) {
    if (*args == '\0') {
        console_puts("usage: write <file> <text>\n");
        return;
    }
    char *text = args;
    while (*text != '\0' && *text != ' ' && *text != '\t') {
        ++text;
    }
    if (*text == '\0') {
        console_puts("usage: write <file> <text>\n");
        return;
    }
    *text++ = '\0';
    text = skip_spaces(text);
    size_t size = strlen(text);
    char disk_name[RAMFS_NAME_MAX];
    char disk_path[RAMFS_PATH_MAX];
    int v3 = diskfs_version() == DISKFS_VERSION_V3;
    int root_file = ramfs_root_file_name(args, disk_name, sizeof(disk_name)) == 0;
    if (v3 && ramfs_canonical_path(args, disk_path, sizeof(disk_path)) != 0) {
        console_puts("write: invalid name or RAMFS error\n");
        return;
    }
    int read_only = diskfs_is_active() && diskfs_is_read_only();
    int status = ramfs_write_file(args, text, size);
    if (status == RAMFS_PERMISSION_DENIED) {
        console_puts("write: permission denied\n");
        return;
    }
    if (status != 0) {
        console_puts("write: invalid name or RAMFS error\n");
        return;
    }
    if (!root_file && !v3) {
        console_puts("written to RAM only; DiskFS v2 is flat\n");
        return;
    }
    if (read_only) {
        console_puts("written to RAM only; legacy DiskFS is read-only\n");
        return;
    }
    if (diskfs_is_active()) {
        const char *target = v3 ? disk_path : disk_name;
        if (diskfs_save_file(target, text, size) != 0) {
            console_puts("write: disk error; file is only in RAM\n");
            return;
        }
        console_puts("written to RAMFS and disk\n");
    } else {
        console_puts("written to RAM only; format confirm to enable disk storage\n");
    }
}

static void remove_file_command(const char *path) {
    if (*path == '\0') {
        console_puts("usage: rm <file>\n");
        return;
    }
    char disk_name[RAMFS_NAME_MAX];
    char disk_path[RAMFS_PATH_MAX];
    int v3 = diskfs_version() == DISKFS_VERSION_V3;
    int root_file = ramfs_root_file_name(path, disk_name, sizeof(disk_name)) == 0;
    if (v3 && ramfs_canonical_path(path, disk_path, sizeof(disk_path)) != 0) {
        console_puts("rm: file not found\n");
        return;
    }
    int read_only = diskfs_is_active() && diskfs_is_read_only();
    int status = ramfs_remove_file(path);
    if (status == RAMFS_PERMISSION_DENIED) {
        console_puts("rm: permission denied\n");
        return;
    }
    if (status != 0) {
        console_puts("rm: file not found\n");
        return;
    }
    if (!root_file && !v3) {
        console_puts("removed from RAM only; DiskFS v2 is flat\n");
        return;
    }
    if (read_only) {
        console_puts("removed from RAM only; legacy DiskFS is read-only\n");
        return;
    }
    const char *target = v3 ? disk_path : disk_name;
    if (diskfs_is_active() && diskfs_delete_file(target) != 0) {
        console_puts("rm: removed from RAM; disk error\n");
        return;
    }
    console_puts("removed\n");
}

static int parse_decimal(const char *text, uint32_t *value) {
    if (text == 0 || *text == '\0' || value == 0) {
        return -1;
    }
    uint64_t parsed = 0;
    while (*text != '\0') {
        if (*text < '0' || *text > '9') {
            return -1;
        }
        parsed = parsed * 10 + (uint32_t)(*text - '0');
        if (parsed > 0xFFFFFFFFULL) {
            return -1;
        }
        ++text;
    }
    *value = (uint32_t)parsed;
    return 0;
}

static void print_nvme_namespaces(void) {
    uint32_t count = nvme_namespace_count();
    if (count == 0) {
        console_puts("nvme: no initialized controller\n");
        return;
    }
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t nsid = nvme_namespace_id(index);
        console_puts("NSID ");
        console_print_decimal(nsid);
        console_puts(": ");
        console_print_decimal(nvme_namespace_sectors(index));
        console_puts(" sectors, ");
        console_print_decimal(nvme_namespace_sector_size(index));
        console_puts(" bytes");
        if (nsid == nvme_current_namespace()) {
            console_puts(" (active)");
        }
        console_putc('\n');
    }
}

static void use_nvme_namespace(const char *args) {
    uint32_t nsid;
    if (parse_decimal(args, &nsid) != 0 || nvme_select_namespace(nsid) != 0) {
        console_puts("nvme: invalid namespace or controller not initialized\n");
        return;
    }
    int status = diskfs_init_nvme();
    console_puts("NVMe namespace ");
    console_print_decimal(nsid);
    if (status == 1) {
        console_puts(" selected and DiskFS mounted\n");
    } else if (status == 0) {
        console_puts(" selected; DiskFS is not active\n");
    } else {
        console_puts(" selected; DiskFS error\n");
    }
}

static int parse_octal_mode(const char *text, uint16_t *mode) {
    if (text == 0 || *text == '\0' || mode == 0) {
        return -1;
    }
    uint32_t value = 0;
    while (*text != '\0') {
        if (*text < '0' || *text > '7') {
            return -1;
        }
        value = value * 8 + (uint32_t)(*text - '0');
        if (value > 0777) {
            return -1;
        }
        ++text;
    }
    *mode = (uint16_t)value;
    return 0;
}

static void change_mode_command(char *args) {
    char *mode_text = args;
    while (*mode_text != '\0' && *mode_text != ' ' && *mode_text != '\t') {
        ++mode_text;
    }
    if (*mode_text == '\0') {
        console_puts("usage: chmod <file> <mode>\n");
        return;
    }
    *mode_text++ = '\0';
    mode_text = skip_spaces(mode_text);
    uint16_t mode;
    int v3 = diskfs_version() == DISKFS_VERSION_V3;
    char disk_path[RAMFS_PATH_MAX];
    if (v3 && ramfs_canonical_path(args, disk_path, sizeof(disk_path)) != 0) {
        console_puts("chmod: permission denied or invalid file/mode\n");
        return;
    }
    if (parse_octal_mode(mode_text, &mode) != 0 || ramfs_set_mode(args, mode) != 0) {
        console_puts("chmod: permission denied or invalid file/mode\n");
        return;
    }
    if (v3 && diskfs_set_mode(disk_path, mode) != 0) {
        console_puts("chmod: disk error; permissions changed only in RAM\n");
        return;
    }
    console_puts("Permissions changed\n");
}

static void shell_execute(char *line) {
    char *command = skip_spaces(line);
    trim_trailing(command);
    if (*command == '\0') {
        return;
    }
    char *args = command;
    while (*args != '\0' && *args != ' ' && *args != '\t') {
        ++args;
    }
    if (*args != '\0') {
        *args = '\0';
        args = skip_spaces(args + 1);
    } else {
        args = command + strlen(command);
    }
    if (strcmp(command, "setup") == 0) {
        setup_run();
    } else if (strcmp(command, "help") == 0) {
        print_help();
    } else if (strcmp(command, "clear") == 0) {
        console_clear();
    } else if (strcmp(command, "echo") == 0) {
        console_puts(args);
        console_putc('\n');
    } else if (strcmp(command, "ps") == 0) {
        print_tasks();
    } else if (strcmp(command, "coredump") == 0) {
        print_core_dump();
    } else if (strcmp(command, "login") == 0) {
        if (*args != '\0') {
            console_puts("usage: login\n");
        } else {
            login_state = 1;
            login_input_length = 0;
            console_puts("Username: ");
        }
    } else if (strcmp(command, "logout") == 0) {
        accounts_logout();
        console_puts("Logged out\n");
    } else if (strcmp(command, "whoami") == 0) {
        print_whoami();
    } else if (strcmp(command, "groups") == 0) {
        print_groups();
    } else if (strcmp(command, "meminfo") == 0) {
        print_meminfo();
    } else if (strcmp(command, "chmod") == 0) {
        change_mode_command(args);
    } else if (strcmp(command, "cat") == 0) {
        if (*args == '\0') {
            console_puts("usage: cat <file>\n");
        } else {
            print_file(args);
        }
    } else if (strcmp(command, "ls") == 0) {
        list_command(args);
    } else if (strcmp(command, "mkdir") == 0) {
        make_directory_command(args);
    } else if (strcmp(command, "cd") == 0) {
        change_directory_command(args);
    } else if (strcmp(command, "pwd") == 0) {
        if (*args != '\0') {
            console_puts("usage: pwd\n");
        } else {
            print_working_directory();
        }
    } else if (strcmp(command, "rmdir") == 0) {
        remove_directory_command(args);
    } else if (strcmp(command, "write") == 0) {
        write_file_command(args);
    } else if (strcmp(command, "rm") == 0) {
        remove_file_command(args);
    } else if (strcmp(command, "nvme") == 0) {
        if (strcmp(args, "reset confirm") == 0) {
            if (nvme_reset_confirm() != 0) {
                console_puts("nvme: controller reset or initialization failed\n");
            } else {
                int status = diskfs_init_nvme();
                if (status == 1) {
                    console_puts("NVMe controller reset and DiskFS mounted\n");
                } else if (status == 0) {
                    console_puts("NVMe controller reset; DiskFS is not active\n");
                } else {
                    console_puts("NVMe controller reset; DiskFS error\n");
                }
            }
        } else if (strcmp(args, "namespaces") == 0) {
            print_nvme_namespaces();
        } else if (strlen(args) > 4 && args[0] == 'u' && args[1] == 's' &&
                   args[2] == 'e' && args[3] == ' ') {
            use_nvme_namespace(skip_spaces(args + 4));
        } else {
            console_puts("usage: nvme reset confirm | namespaces | use <nsid>\n");
        }
    } else if (strcmp(command, "fsck") == 0) {
        int repair = strcmp(args, "repair confirm") == 0;
        if (*args != '\0' && !repair) {
            console_puts("usage: fsck | fsck repair confirm\n");
        } else if (repair && accounts_current_uid() != 0) {
            console_puts("fsck: repair requires root\n");
        } else {
            int status = diskfs_fsck(repair);
            if (status == DISKFS_FSCK_OK) {
                console_puts("fsck: DiskFS OK\n");
            } else if (status == DISKFS_FSCK_ERRORS) {
                console_puts("fsck: errors found; use 'fsck repair confirm'\n");
            } else if (status == DISKFS_FSCK_REPAIRED) {
                console_puts("fsck: metadata repaired; reboot to verify\n");
            } else if (repair) {
                console_puts("fsck: repair requires a valid writable DiskFS\n");
            } else {
                console_puts("fsck: no readable DiskFS metadata\n");
            }
        }
    } else if (strcmp(command, "format") == 0) {
        if (strcmp(args, "v3 confirm") == 0) {
            if (diskfs_format_v3() != 0) {
                console_puts("format: no writable data disk or ATA error\n");
            } else {
                console_puts("Data disk formatted as DiskFS v3; RAMFS cleared\n");
            }
        } else if (strcmp(args, "confirm") != 0) {
            console_puts("format: danger, this erases the data disk; use 'format confirm' or 'format v3 confirm'\n");
        } else if (diskfs_format() != 0) {
            console_puts("format: no writable data disk or ATA error\n");
        } else {
            console_puts("Data disk formatted; RAMFS cleared\n");
        }
    } else {
        console_puts("Unknown command: ");
        console_puts(command);
        console_puts("\nType 'help' for commands.\n");
    }
}

void shell_run(void) {
    char line[SHELL_LINE_MAX];
    size_t length = 0;
    setup_load_config();
    console_puts("Lumos shell: RAMFS + DiskFS\n");
    console_puts("Type 'help' for commands.\n");
    console_puts(SHELL_PROMPT);
    for (;;) {
        usb_hid_poll();
        ui_server_poll();
        int character = keyboard_getchar();
        if (character < 0) {
            __asm__ volatile("hlt");
            continue;
        }
        if (login_state != 0) {
            if (character == '\n' || character == '\r') {
                console_putc('\n');
                line[login_input_length] = '\0';
                if (login_state == 1) {
                    if (login_input_length == 0 || login_input_length >= ACCOUNT_NAME_MAX) {
                        login_state = 0;
                        console_puts("Login failed\n");
                        console_puts(SHELL_PROMPT);
                    } else {
                        memcpy(login_username, line, login_input_length + 1);
                        login_state = 2;
                        console_puts("Password: ");
                    }
                } else {
                    if (login_input_length > ACCOUNT_PASSWORD_MAX) {
                        console_puts("Login failed\n");
                    } else {
                        memcpy(login_password, line, login_input_length + 1);
                        if (accounts_login(login_username, login_password) == 0) {
                            console_puts("Login successful\n");
                        } else {
                            console_puts("Login failed\n");
                        }
                    }
                    memset(login_password, 0, sizeof(login_password));
                    login_state = 0;
                    console_puts(SHELL_PROMPT);
                }
                login_input_length = 0;
            } else if (character == '\b') {
                if (login_input_length > 0) {
                    --login_input_length;
                    if (login_state == 1) {
                        console_puts("\b \b");
                    }
                }
            } else if (character >= 32 && character <= 126 &&
                       login_input_length + 1 < SHELL_LINE_MAX) {
                line[login_input_length++] = (char)character;
                if (login_state == 1) {
                    console_putc((char)character);
                }
            }
            continue;
        }
        if (character == '\n' || character == '\r') {
            console_putc('\n');
            line[length] = '\0';
            shell_execute(line);
            length = 0;
            if (login_state == 0) {
                console_puts(SHELL_PROMPT);
            }
        } else if (character == '\b') {
            if (length > 0) {
                --length;
                console_puts("\b \b");
            }
        } else if (character >= 32 && character <= 126 && length + 1 < SHELL_LINE_MAX) {
            line[length++] = (char)character;
            console_putc((char)character);
        }
    }
}
