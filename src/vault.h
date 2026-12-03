#ifndef VAULT_H
#define VAULT_H

#define DEFAULT_VAULT_FILE "passwords.vault"

#define VAULT_SERVICE_SIZE 64
#define VAULT_USERNAME_SIZE 64
#define VAULT_PASSWORD_SIZE 128

struct VaultRecord {
    char service[VAULT_SERVICE_SIZE];
    char username[VAULT_USERNAME_SIZE];
    char password[VAULT_PASSWORD_SIZE];
};

struct VaultData {
    unsigned int count;
    struct VaultRecord records[16];
};

enum VaultStatus {
    VAULT_SUCCESS = 0,
    VAULT_FAILURE = -1,
    VAULT_ALREADY_EXISTS = -2,
    VAULT_DOES_NOT_EXIST = -3,
    VAULT_AUTH_FAILED = -4,
    VAULT_FULL = -5
};

int vault_create(
    const char *path,
    const char *master_password,
    const struct VaultData *data
);

int vault_unlock(
    const char *path,
    const char *master_password,
    struct VaultData *data);

int vault_add_entry(
    const char *path,
    const char *master_password,
    const struct VaultRecord *entry
);

/* Index is zero-based. A NULL replacement deletes the record. */
int vault_change_entry(
    const char *path,
    const char *master_password,
    unsigned int index,
    const struct VaultRecord *replacement
);

void vault_record_clear(struct VaultRecord *record);
void vault_data_clear(struct VaultData *data);

#endif