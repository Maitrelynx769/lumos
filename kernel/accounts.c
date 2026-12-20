#include "accounts.h"
#include "libc.h"
#include "sha256.h"

#define ACCOUNTS_MAX_USERS 4
#define ACCOUNTS_MAX_GROUPS 4
#define ACCOUNTS_MAX_MEMBERS 4

struct user_account {
    int used;
    char name[ACCOUNT_NAME_MAX];
    uint32_t uid;
    uint32_t primary_gid;
    uint8_t salt[16];
    uint8_t password_hash[32];
    int has_password;
};

struct group_account {
    int used;
    char name[ACCOUNT_NAME_MAX];
    uint32_t gid;
    uint32_t members[ACCOUNTS_MAX_MEMBERS];
    size_t member_count;
};

static struct user_account users[ACCOUNTS_MAX_USERS];
static struct group_account groups[ACCOUNTS_MAX_GROUPS];
static uint32_t current_uid;
static uint32_t current_gid;
static int initialized;

static int bytes_equal(const uint8_t *left, const uint8_t *right, size_t size) {
    for (size_t index = 0; index < size; ++index) {
        if (left[index] != right[index]) {
            return 0;
        }
    }
    return 1;
}

static struct user_account *find_user_by_name(const char *name) {
    for (size_t index = 0; index < ACCOUNTS_MAX_USERS; ++index) {
        if (users[index].used && strcmp(users[index].name, name) == 0) {
            return &users[index];
        }
    }
    return 0;
}

static struct user_account *find_user_by_uid(uint32_t uid) {
    for (size_t index = 0; index < ACCOUNTS_MAX_USERS; ++index) {
        if (users[index].used && users[index].uid == uid) {
            return &users[index];
        }
    }
    return 0;
}

static struct group_account *find_group_by_gid(uint32_t gid) {
    for (size_t index = 0; index < ACCOUNTS_MAX_GROUPS; ++index) {
        if (groups[index].used && groups[index].gid == gid) {
            return &groups[index];
        }
    }
    return 0;
}

static int group_has_member(const struct group_account *group, uint32_t uid) {
    for (size_t index = 0; index < group->member_count; ++index) {
        if (group->members[index] == uid) {
            return 1;
        }
    }
    return 0;
}

static int user_in_group(uint32_t uid, uint32_t gid) {
    struct user_account *user = find_user_by_uid(uid);
    if (user != 0 && user->primary_gid == gid) {
        return 1;
    }
    struct group_account *group = find_group_by_gid(gid);
    return group != 0 && group_has_member(group, uid);
}

static void hash_password(const uint8_t salt[16], const char *password, uint8_t output[32]) {
    uint8_t input[16 + ACCOUNT_PASSWORD_MAX];
    size_t password_length = strlen(password);
    memcpy(input, salt, 16);
    memcpy(input + 16, password, password_length);
    sha256(input, 16 + password_length, output);
}

static int set_password(struct user_account *user, const char *password) {
    size_t length = strlen(password);
    if (length > ACCOUNT_PASSWORD_MAX) {
        return -1;
    }
    for (size_t index = 0; index < 16; ++index) {
        user->salt[index] = (uint8_t)(user->uid + index * 29);
    }
    hash_password(user->salt, password, user->password_hash);
    user->has_password = 1;
    return 0;
}

static int add_user(const char *name, uint32_t uid, uint32_t gid, const char *password) {
    for (size_t index = 0; index < ACCOUNTS_MAX_USERS; ++index) {
        if (!users[index].used) {
            struct user_account *user = &users[index];
            if (strlen(name) >= ACCOUNT_NAME_MAX) {
                return -1;
            }
            user->used = 1;
            memcpy(user->name, name, strlen(name) + 1);
            user->uid = uid;
            user->primary_gid = gid;
            if (password != 0 && set_password(user, password) != 0) {
                return -1;
            }
            return 0;
        }
    }
    return -1;
}

static int add_group(const char *name, uint32_t gid, const uint32_t *members, size_t count) {
    for (size_t index = 0; index < ACCOUNTS_MAX_GROUPS; ++index) {
        if (!groups[index].used) {
            if (strlen(name) >= ACCOUNT_NAME_MAX || count > ACCOUNTS_MAX_MEMBERS) {
                return -1;
            }
            struct group_account *group = &groups[index];
            group->used = 1;
            memcpy(group->name, name, strlen(name) + 1);
            group->gid = gid;
            group->member_count = count;
            for (size_t member = 0; member < count; ++member) {
                group->members[member] = members[member];
            }
            return 0;
        }
    }
    return -1;
}

static void set_guest(void) {
    current_uid = ACCOUNT_GUEST_UID;
    current_gid = ACCOUNT_GUEST_UID;
}

int accounts_init(void) {
    memset(users, 0, sizeof(users));
    memset(groups, 0, sizeof(groups));
    initialized = 0;
    if (add_user("root", 0, 0, "root") != 0 ||
        add_user("alice", 1000, 1000, "alice") != 0 ||
        add_user("bob", 1001, 1000, "bob") != 0 ||
        add_user("guest", ACCOUNT_GUEST_UID, ACCOUNT_GUEST_UID, 0) != 0) {
        return -1;
    }
    const uint32_t root_members[] = {0};
    const uint32_t user_members[] = {1000, 1001};
    const uint32_t admin_members[] = {0, 1000};
    const uint32_t guest_members[] = {ACCOUNT_GUEST_UID};
    if (add_group("root", 0, root_members, 1) != 0 ||
        add_group("users", 1000, user_members, 2) != 0 ||
        add_group("admins", 1001, admin_members, 2) != 0 ||
        add_group("guests", ACCOUNT_GUEST_UID, guest_members, 1) != 0) {
        return -1;
    }
    current_uid = 0;
    current_gid = 0;
    initialized = 1;
    return 0;
}

int accounts_login(const char *username, const char *password) {
    if (!initialized || username == 0 || password == 0 || strlen(password) > ACCOUNT_PASSWORD_MAX) {
        set_guest();
        return -1;
    }
    struct user_account *user = find_user_by_name(username);
    if (user == 0 || !user->has_password) {
        set_guest();
        return -1;
    }
    uint8_t candidate[32];
    hash_password(user->salt, password, candidate);
    uint8_t difference = 0;
    for (size_t index = 0; index < 32; ++index) {
        difference |= candidate[index] ^ user->password_hash[index];
    }
    if (difference != 0) {
        set_guest();
        return -1;
    }
    current_uid = user->uid;
    current_gid = user->primary_gid;
    return 0;
}

void accounts_logout(void) {
    set_guest();
}

const char *accounts_current_name(void) {
    struct user_account *user = find_user_by_uid(current_uid);
    return user == 0 ? "guest" : user->name;
}

uint32_t accounts_current_uid(void) {
    return current_uid;
}

uint32_t accounts_current_gid(void) {
    return current_gid;
}

size_t accounts_current_groups(uint32_t *gids, size_t maximum) {
    if (!initialized || gids == 0) {
        return 0;
    }
    size_t count = 0;
    for (size_t index = 0; index < ACCOUNTS_MAX_GROUPS; ++index) {
        if (!groups[index].used) {
            continue;
        }
        if (groups[index].gid == current_gid || group_has_member(&groups[index], current_uid)) {
            if (count < maximum) {
                gids[count] = groups[index].gid;
            }
            ++count;
        }
    }
    return count;
}

const char *accounts_group_name(uint32_t gid) {
    struct group_account *group = find_group_by_gid(gid);
    return group == 0 ? "unknown" : group->name;
}

int accounts_check_permission(uint32_t owner_uid, uint32_t owner_gid, uint16_t mode, uint8_t requested) {
    if (!initialized || (requested & ~7) != 0) {
        return -1;
    }
    if (current_uid == 0) {
        return 0;
    }
    unsigned shift = 0;
    if (current_uid == owner_uid) {
        shift = 6;
    } else if (user_in_group(current_uid, owner_gid)) {
        shift = 3;
    }
    uint8_t allowed = (mode >> shift) & 7;
    return (allowed & requested) == requested ? 0 : -1;
}

int accounts_self_test(void) {
    static const uint8_t expected[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad
    };
    uint8_t digest[32];
    uint32_t saved_uid = current_uid;
    uint32_t saved_gid = current_gid;
    uint32_t gids[4];
    int result = -1;
    sha256((const uint8_t *)"abc", 3, digest);
    if (!bytes_equal(digest, expected, sizeof(expected))) {
        goto cleanup;
    }
    if (accounts_login("alice", "alice") != 0 || accounts_current_uid() != 1000) {
        goto cleanup;
    }
    if (accounts_current_groups(gids, 4) != 2 || gids[0] != 1000 || gids[1] != 1001) {
        goto cleanup;
    }
    if (accounts_login("alice", "badpass") == 0 || accounts_current_uid() != ACCOUNT_GUEST_UID) {
        goto cleanup;
    }
    if (accounts_login("alice", "alice") != 0 ||
        accounts_check_permission(1000, 1000, 0640, ACCOUNT_PERMISSION_READ) != 0 ||
        accounts_check_permission(1000, 1000, 0640, ACCOUNT_PERMISSION_WRITE) != 0 ||
        accounts_check_permission(1000, 1000, 0640, ACCOUNT_PERMISSION_EXEC) == 0) {
        goto cleanup;
    }
    if (accounts_login("bob", "bob") != 0 ||
        accounts_check_permission(1000, 1000, 0640, ACCOUNT_PERMISSION_READ) != 0 ||
        accounts_check_permission(1000, 1000, 0640, ACCOUNT_PERMISSION_WRITE) == 0) {
        goto cleanup;
    }
    accounts_logout();
    if (accounts_check_permission(1000, 1000, 0640, ACCOUNT_PERMISSION_READ) == 0) {
        goto cleanup;
    }
    if (accounts_login("alice", "alice") != 0 ||
        accounts_check_permission(0, 1001, 0060, ACCOUNT_PERMISSION_WRITE) != 0) {
        goto cleanup;
    }
    if (accounts_login("bob", "bob") != 0 ||
        accounts_check_permission(0, 1001, 0060, ACCOUNT_PERMISSION_WRITE) == 0) {
        goto cleanup;
    }
    if (accounts_login("root", "root") != 0 ||
        accounts_check_permission(1000, 1000, 0000, ACCOUNT_PERMISSION_WRITE) != 0) {
        goto cleanup;
    }
    result = 0;
cleanup:
    current_uid = saved_uid;
    current_gid = saved_gid;
    return result;
}
