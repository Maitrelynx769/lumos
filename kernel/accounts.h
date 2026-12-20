#ifndef LUMOS_ACCOUNTS_H
#define LUMOS_ACCOUNTS_H

#include <stddef.h>
#include <stdint.h>

#define ACCOUNT_NAME_MAX 16
#define ACCOUNT_PASSWORD_MAX 63
#define ACCOUNT_GUEST_UID 65534
#define ACCOUNT_PERMISSION_READ 4
#define ACCOUNT_PERMISSION_WRITE 2
#define ACCOUNT_PERMISSION_EXEC 1

int accounts_init(void);
int accounts_self_test(void);
int accounts_login(const char *username, const char *password);
void accounts_logout(void);
const char *accounts_current_name(void);
uint32_t accounts_current_uid(void);
uint32_t accounts_current_gid(void);
size_t accounts_current_groups(uint32_t *gids, size_t maximum);
const char *accounts_group_name(uint32_t gid);
int accounts_check_permission(uint32_t owner_uid, uint32_t owner_gid, uint16_t mode, uint8_t requested);

#endif
