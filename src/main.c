#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sodium.h>
#include <sys/stat.h>
#include <unistd.h>

#include "input.h"
#include "vault.h"

#define MASTER_PASSWORD_MAX 256

static void print_field(const char *label, const char *value)
{
    fputs(label, stdout);
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        if (*p < 0x20 || *p == 0x7f) {
            printf("\\x%02X", (unsigned int)*p);
        } else {
            putchar(*p);
        }
    }
    putchar('\n');
}

static void print_entry(const struct VaultRecord *entry, unsigned int number)
{
    printf("\nEntry %u\n", number);
    print_field("Service: ", entry->service);
    print_field("Username: ", entry->username);
    puts("Password: ********");
}

static int read_entry(struct VaultRecord *entry)
{
    return get_text_input("Service: ", entry->service, sizeof entry->service) == 0 &&
           get_text_input("Username: ", entry->username, sizeof entry->username) == 0 &&
           get_hidden_input("Password to store: ", entry->password,
                            sizeof entry->password) == 0;
}

static int select_entry(unsigned int count, unsigned int *index)
{
    char number[8] = {0};
    if (get_text_input("Entry number: ", number, sizeof number) != 0 ||
        number[0] < '1' || number[0] > '9') {
        return 0;
    }

    char *end;
    unsigned long selected = strtoul(number, &end, 10);
    if (*end != '\0' || selected > count) {
        return 0;
    }

    *index = (unsigned int)selected - 1;
    return 1;
}

static int use_entry(int option)
{
    char password[MASTER_PASSWORD_MAX] = {0};
    struct VaultData data = {0};
    struct VaultRecord replacement = {0};
    int status = VAULT_FAILURE;
    unsigned int index;

    if (get_hidden_input("Enter master password: ", password,
                         sizeof password) == 0) {
        status = vault_unlock(DEFAULT_VAULT_FILE, password, &data);
    }
    fprintf(stderr, "event=vault_unlock result=%s\n",
            status == VAULT_SUCCESS ? "success" : "failure");

    if (status == VAULT_SUCCESS) {
        status = VAULT_FAILURE;
        for (unsigned int i = 0; i < data.count; ++i) {
            printf("%u. ", i + 1);
            print_field("", data.records[i].service);
            print_field("   Username: ", data.records[i].username);
        }

        if (data.count == 0) {
            puts("Vault is empty.");
        } else if (select_entry(data.count, &index)) {
            if (option == 5) {
                print_entry(&data.records[index], index + 1);
                status = VAULT_SUCCESS;
            } else if (option == 7 || read_entry(&replacement)) {
                vault_data_clear(&data);
                status = vault_change_entry(DEFAULT_VAULT_FILE, password, index,
                                            option == 6 ? &replacement : NULL);
            }
        }
    }

    sodium_memzero(password, sizeof password);
    vault_data_clear(&data);
    vault_record_clear(&replacement);

    const char *event = option == 5 ? "vault_get_entry" :
                        option == 6 ? "vault_update_entry" : "vault_delete_entry";
    fprintf(stderr, "event=%s result=%s\n", event,
            status == VAULT_SUCCESS ? "success" : "failure");
    if (status != VAULT_SUCCESS) {
        fputs("Unable to complete the entry operation.\n", stderr);
        return 1;
    }
    if (option == 6) {
        puts("Entry updated.");
    } else if (option == 7) {
        puts("Entry deleted.");
    }
    return 0;
}

int main(void)
{
    int option;

    int vault_status;

    char master_password[MASTER_PASSWORD_MAX] = {0};
    char password_confirmation[MASTER_PASSWORD_MAX] = {0};

    if (sodium_init() < 0) {
        fprintf(stderr, "Failed to initialize the application.\n");
        return 1;
    }

    printf("Secure Password Manager\n");
    printf("Cryptographic library initialized.\n");
    printf("\n");
    printf("1. Create vault\n");
    printf("2. Unlock vault\n");
    printf("3. Exit\n");
    printf("4. Add entry to existing vault\n");

    puts("5. View an entry");
    puts("6. Update an entry");
    puts("7. Delete an entry");

    char choice[8] = {0};

    if (get_text_input("Choose an option: ", choice, sizeof choice) != 0 ||
        choice[0] < '1' || choice[0] > '7' || choice[1] != '\0') {
        fputs("Invalid option.\n", stderr);
        return 1;
    }

    option = choice[0] - '0';

    if (option != 3) {
        struct stat directory;
        int directory_fd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

        if (directory_fd < 0 || fstat(directory_fd, &directory) != 0 ||
            directory.st_uid != geteuid() ||
            (directory.st_mode & (S_IWGRP | S_IWOTH)) != 0 ||
            flock(directory_fd, LOCK_EX | LOCK_NB) != 0) {
            fputs("Unable to use the vault in this directory.\n", stderr);
            return 1;
        }
        /* The process holds the directory lock for this one CLI operation. */
    }

    switch (option) {
        case 1: {
            struct VaultData data = {0};
            const size_t max_entries =
                sizeof data.records / sizeof data.records[0];
            int input_ok = 1;

            if (get_hidden_input(
                    "Create master password: ",
                    master_password,
                    sizeof master_password) != 0) {
                sodium_memzero(master_password, sizeof master_password);
                fprintf(stderr, "Unable to read master password.\n");
                return 1;
            }

            if (get_hidden_input(
                    "Confirm master password: ",
                    password_confirmation,
                    sizeof password_confirmation) != 0) {
                sodium_memzero(master_password, sizeof master_password);
                sodium_memzero(password_confirmation, sizeof password_confirmation);
                fprintf(stderr, "Unable to read password confirmation.\n");
                return 1;
            }

            int passwords_match = sodium_memcmp(
                master_password,
                password_confirmation,
                sizeof master_password
            ) == 0;
            sodium_memzero(password_confirmation, sizeof password_confirmation);

            if (!passwords_match) {
                sodium_memzero(master_password, sizeof master_password);
                fprintf(stderr, "Master passwords do not match.\n");
                break;
            }

            while (data.count < max_entries) {
                struct VaultRecord *entry = &data.records[data.count];
                printf("\nEntry %u\n", data.count + 1);

                if (!read_entry(entry)) {
                    fprintf(stderr, "Invalid or incomplete entry.\n");
                    input_ok = 0;
                    break;
                }

                ++data.count;

                if (data.count == max_entries) {
                    printf("Entry limit reached.\n");
                    break;
                }

                char answer[8] = {0};
                if (get_text_input("Add another entry? (y/n): ",
                                   answer, sizeof answer) != 0 ||
                    answer[1] != '\0') {
                    fprintf(stderr, "Invalid answer. Vault was not created.\n");
                    input_ok = 0;
                    break;
                }

                if (answer[0] == 'n' || answer[0] == 'N') {
                    break;
                }
                if (answer[0] != 'y' && answer[0] != 'Y') {
                    fprintf(stderr, "Invalid answer. Vault was not created.\n");
                    input_ok = 0;
                    break;
                }
            }

             if (input_ok) {
                vault_status = vault_create(
                    DEFAULT_VAULT_FILE, master_password, &data
                );
                fprintf(stderr, "event=vault_create result=%s\n",
                        vault_status == VAULT_SUCCESS ? "success" : "failure");
            }

            vault_data_clear(&data);
            sodium_memzero(master_password, sizeof master_password);

            if (!input_ok) {
                return 1;
            }

            if (vault_status == VAULT_SUCCESS) {
                printf("Encrypted vault created successfully.\n");
            } else if (vault_status == VAULT_ALREADY_EXISTS) {
                fprintf(stderr, "Vault already exists.\n");
            } else {
                fprintf(stderr, "Unable to create vault.\n");
            }

            break;
        }

        case 2: {
            if (get_hidden_input(
                    "Enter master password: ",
                    master_password,
                    sizeof master_password) != 0) {
                sodium_memzero(master_password, sizeof master_password);
                fprintf(stderr, "Unable to read master password.\n");
                return 1;
            }

            struct VaultData unlocked_data = {0};
            vault_status = vault_unlock(
                DEFAULT_VAULT_FILE,
                master_password,
                &unlocked_data
            );
            fprintf(stderr, "event=vault_unlock result=%s\n",
                    vault_status == VAULT_SUCCESS ? "success" : "failure");

            sodium_memzero(master_password, sizeof master_password);

            if (vault_status == VAULT_SUCCESS) {
                printf("Vault unlocked successfully.\n");

                if (unlocked_data.count == 0) {
                    printf("Vault is empty.\n");
                }

                for (unsigned int i = 0; i < unlocked_data.count; ++i) {
                    print_entry(&unlocked_data.records[i], i + 1);
                }
            } else if (vault_status == VAULT_DOES_NOT_EXIST) {
                fprintf(stderr, "Vault does not exist.\n");
            } else if (vault_status == VAULT_AUTH_FAILED) {
                fprintf(stderr, "Incorrect master password or damaged vault.\n");
            } else {
                fprintf(stderr, "Unable to unlock vault.\n");
            }

            vault_data_clear(&unlocked_data);
            break;
        }

        case 3:
            printf("Goodbye.\n");
            break;

        case 4: {
            struct VaultRecord entry = {0};

            if (get_hidden_input("Enter master password: ",
                                 master_password,
                                 sizeof master_password) != 0 ||
                !read_entry(&entry)) {
                vault_status = VAULT_FAILURE;
            } else {
                vault_status = vault_add_entry(
                    DEFAULT_VAULT_FILE, master_password, &entry
                );

                fprintf(stderr, "event=vault_add_entry result=%s\n",
                        vault_status == VAULT_SUCCESS ? "success" : "failure");

            }

            sodium_memzero(master_password, sizeof master_password);
            vault_record_clear(&entry);

            if (vault_status == VAULT_SUCCESS) {
                puts("Entry added.");
            } else if (vault_status == VAULT_FULL) {
                fputs("Vault is full.\n", stderr);
            } else {
                fputs("Unable to add entry.\n", stderr);
            }

            break;
        }

        case 5:
        case 6:
        case 7:
            return use_entry(option);

        default:
            printf("Invalid option.\n");
            break;
    }

    sodium_memzero(master_password, sizeof master_password);
    sodium_memzero(password_confirmation, sizeof password_confirmation);

    return 0;
}