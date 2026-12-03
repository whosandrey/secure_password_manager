#define _POSIX_C_SOURCE 200809L

#include "vault.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <sodium.h>

#define VAULT_VERSION 3U
#define VAULT_MAGIC_SIZE 8U
#define STORED_U64_SIZE 8U

#define VAULT_PAYLOAD_SIZE             \
    (VAULT_SERVICE_SIZE              \
     + VAULT_USERNAME_SIZE           \
     + VAULT_PASSWORD_SIZE)

#define VAULT_HEADER_SIZE                                      \
    (VAULT_MAGIC_SIZE + 2U + STORED_U64_SIZE + STORED_U64_SIZE \
     + crypto_pwhash_SALTBYTES                                 \
     + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES            \
     + STORED_U64_SIZE)

#define VAULT_RECORD_LIMIT 16U
#define VAULT_MAX_PAYLOAD_SIZE (1U + VAULT_RECORD_LIMIT * VAULT_PAYLOAD_SIZE)

static const unsigned char VAULT_MAGIC[VAULT_MAGIC_SIZE] = {
    'S', 'P', 'M', 'V', 'A', 'U', 'L', 'T'
};

static int write_all(
    int file_descriptor,
    const unsigned char *data,
    size_t data_size)
{
    size_t written = 0;

    while (written < data_size) {
        ssize_t result = write(
            file_descriptor,
            data + written,
            data_size - written
        );

        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }

            return -1;
        }

        if (result == 0) {
            return -1;
        }

        written += (size_t) result;
    }

    return 0;
}

static int read_all(
    int file_descriptor,
    unsigned char *data,
    size_t data_size)
{
    size_t received = 0;

    while (received < data_size) {
        ssize_t result = read(
            file_descriptor,
            data + received,
            data_size - received
        );

        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }

            return -1;
        }

        if (result == 0) {
            return -1;
        }

        received += (size_t) result;
    }

    return 0;
}

static void store_u64_le(
    unsigned char output[STORED_U64_SIZE],
    uint64_t value)
{
    size_t index;

    for (index = 0; index < STORED_U64_SIZE; index++) {
        output[index] = (unsigned char) (value & 0xffU);
        value >>= 8U;
    }
}

static uint64_t load_u64_le(
    const unsigned char input[STORED_U64_SIZE])
{
    uint64_t value = 0;
    size_t index;

    for (index = 0; index < STORED_U64_SIZE; index++) {
        value |= ((uint64_t) input[index]) << (index * 8U);
    }

    return value;
}

static int field_is_valid(
    const char *field,
    size_t field_size)
{
    if (field == NULL || field[0] == '\0') {
        return 0;
    }

    return memchr(field, '\0', field_size) != NULL;
}

static int record_is_valid(
    const struct VaultRecord *record)
{
    if (record == NULL) {
        return 0;
    }

    return field_is_valid(
               record->service,
               sizeof record->service
           )
        && field_is_valid(
               record->username,
               sizeof record->username
           )
        && field_is_valid(
               record->password,
               sizeof record->password
           );
}

static void serialize_record(
    const struct VaultRecord *record,
    unsigned char payload[VAULT_PAYLOAD_SIZE])
{
    size_t offset = 0;
    size_t length;

    memset(payload, 0, VAULT_PAYLOAD_SIZE);

    length = strnlen(
        record->service,
        sizeof record->service
    );
    memcpy(payload + offset, record->service, length);
    offset += VAULT_SERVICE_SIZE;

    length = strnlen(
        record->username,
        sizeof record->username
    );
    memcpy(payload + offset, record->username, length);
    offset += VAULT_USERNAME_SIZE;

    length = strnlen(
        record->password,
        sizeof record->password
    );
    memcpy(payload + offset, record->password, length);
}

static size_t serialize_vault_data(
    const struct VaultData *data,
    unsigned char *payload,
    size_t capacity)
{
    if (data == NULL || payload == NULL || data->count > VAULT_RECORD_LIMIT) {
        return 0;
    }

    size_t needed = 1 + data->count * VAULT_PAYLOAD_SIZE;
    if (capacity < needed) {
        return 0;
    }

    for (unsigned int i = 0; i < data->count; ++i) {
        if (!record_is_valid(&data->records[i])) {
            return 0;
        }
    }

    payload[0] = (unsigned char)data->count;

    for (unsigned int i = 0; i < data->count; ++i) {
        size_t offset = 1 + i * VAULT_PAYLOAD_SIZE;
        serialize_record(&data->records[i], payload + offset);
    }

    return needed;
}

static int deserialize_record(
    const unsigned char payload[VAULT_PAYLOAD_SIZE],
    struct VaultRecord *record)
{
    size_t service_offset = 0;
    size_t username_offset = VAULT_SERVICE_SIZE;
    size_t password_offset =
        VAULT_SERVICE_SIZE + VAULT_USERNAME_SIZE;

    if (record == NULL) {
        return -1;
    }

    if (memchr(
            payload + service_offset,
            '\0',
            VAULT_SERVICE_SIZE) == NULL ||
        memchr(
            payload + username_offset,
            '\0',
            VAULT_USERNAME_SIZE) == NULL ||
        memchr(
            payload + password_offset,
            '\0',
            VAULT_PASSWORD_SIZE) == NULL) {
        return -1;
    }

    memset(record, 0, sizeof *record);

    memcpy(
        record->service,
        payload + service_offset,
        VAULT_SERVICE_SIZE
    );

    memcpy(
        record->username,
        payload + username_offset,
        VAULT_USERNAME_SIZE
    );

    memcpy(
        record->password,
        payload + password_offset,
        VAULT_PASSWORD_SIZE
    );

    if (!record_is_valid(record)) {
        vault_record_clear(record);
        return -1;
    }

    return 0;
}

static int deserialize_vault_data(
    const unsigned char *payload,
    size_t payload_size,
    struct VaultData *data)
{
    if (data == NULL) {
        return -1;
    }
    vault_data_clear(data);

    if (payload == NULL || payload_size == 0) {
        return -1;
    }

    unsigned int count = payload[0];
    if (count > VAULT_RECORD_LIMIT || payload_size != 1 + count * VAULT_PAYLOAD_SIZE) {
        return -1;
    }

    for (unsigned int i = 0; i < count; ++i) {
        size_t offset = 1 + i * VAULT_PAYLOAD_SIZE;

        if (deserialize_record(payload + offset, &data->records[i]) != 0) {
            vault_data_clear(data);
            return -1;
        }
    }

    data->count = count;
    return 0;
}

void vault_record_clear(struct VaultRecord *record)
{
    if (record != NULL) {
        sodium_memzero(record, sizeof *record);
    }
}

int vault_create(
    const char *path,
    const char *master_password,
    const struct VaultData *data)
{
    unsigned char header[VAULT_HEADER_SIZE];
    unsigned char payload[VAULT_MAX_PAYLOAD_SIZE];
    unsigned char salt[crypto_pwhash_SALTBYTES];
    unsigned char nonce[
        crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
    ];
    unsigned char key[
        crypto_aead_xchacha20poly1305_ietf_KEYBYTES
    ] = {0};
    unsigned char ciphertext[
        sizeof payload + crypto_aead_xchacha20poly1305_ietf_ABYTES
    ];

    unsigned long long ciphertext_size = 0;
    unsigned long long operations =
        crypto_pwhash_OPSLIMIT_INTERACTIVE;
    size_t memory = crypto_pwhash_MEMLIMIT_INTERACTIVE;

    size_t offset = 0;
    int file_descriptor = -1;
    int status = VAULT_FAILURE;

    if (path == NULL ||
        master_password == NULL ||
        master_password[0] == '\0' ||
        data == NULL) {
        return VAULT_FAILURE;
    }

    size_t payload_size = serialize_vault_data(data, payload, sizeof payload);
    if (payload_size == 0) {
        return VAULT_FAILURE;
    }

    size_t expected_ciphertext_size =
        payload_size + crypto_aead_xchacha20poly1305_ietf_ABYTES;

    randombytes_buf(salt, sizeof salt);
    randombytes_buf(nonce, sizeof nonce);

    memcpy(header + offset, VAULT_MAGIC, VAULT_MAGIC_SIZE);
    offset += VAULT_MAGIC_SIZE;

    header[offset++] = VAULT_VERSION;
    header[offset++] =
        (unsigned char) crypto_pwhash_ALG_ARGON2ID13;

    store_u64_le(header + offset, (uint64_t) operations);
    offset += STORED_U64_SIZE;

    store_u64_le(header + offset, (uint64_t) memory);
    offset += STORED_U64_SIZE;

    memcpy(header + offset, salt, sizeof salt);
    offset += sizeof salt;

    memcpy(header + offset, nonce, sizeof nonce);
    offset += sizeof nonce;

    store_u64_le(
        header + offset,
        (uint64_t) expected_ciphertext_size
    );

    if (crypto_pwhash(
            key,
            sizeof key,
            master_password,
            strlen(master_password),
            salt,
            operations,
            memory,
            crypto_pwhash_ALG_ARGON2ID13) != 0) {
        sodium_memzero(payload, sizeof payload);
        sodium_memzero(key, sizeof key);
        return VAULT_FAILURE;
    }

    if (crypto_aead_xchacha20poly1305_ietf_encrypt(
            ciphertext,
            &ciphertext_size,
            payload,
            payload_size,
            header,
            sizeof header,
            NULL,
            nonce,
            key) != 0 ||
        ciphertext_size != expected_ciphertext_size) {
        sodium_memzero(payload, sizeof payload);
        sodium_memzero(key, sizeof key);
        return VAULT_FAILURE;
    }

    file_descriptor = open(
        path,
        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
        S_IRUSR | S_IWUSR
    );

    if (file_descriptor < 0) {
        int open_error = errno;
        sodium_memzero(payload, sizeof payload);
        sodium_memzero(key, sizeof key);

        if (open_error == EEXIST) {
            return VAULT_ALREADY_EXISTS;
        }

        return VAULT_FAILURE;
    }

    if (write_all(
            file_descriptor,
            header,
            sizeof header) != 0 ||
        write_all(
            file_descriptor,
            ciphertext,
            (size_t) ciphertext_size) != 0 ||
        fsync(file_descriptor) != 0) {
        goto cleanup;
    }

    if (close(file_descriptor) != 0) {
        file_descriptor = -1;
        goto cleanup;
    }

    file_descriptor = -1;
    status = VAULT_SUCCESS;

cleanup:
    if (file_descriptor >= 0) {
        close(file_descriptor);
    }

    if (status != VAULT_SUCCESS) {
        unlink(path);
    }

    sodium_memzero(payload, sizeof payload);
    sodium_memzero(key, sizeof key);
    return status;
}

int vault_unlock(
    const char *path,
    const char *master_password,
    struct VaultData *data)
{
    unsigned char header[VAULT_HEADER_SIZE];
    unsigned char payload[VAULT_MAX_PAYLOAD_SIZE];
    unsigned char ciphertext[
        sizeof payload + crypto_aead_xchacha20poly1305_ietf_ABYTES
    ];
    unsigned char salt[crypto_pwhash_SALTBYTES];
    unsigned char nonce[
        crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
    ];
    unsigned char key[
        crypto_aead_xchacha20poly1305_ietf_KEYBYTES
    ] = {0};

    unsigned long long payload_size = 0;
    uint64_t stored_operations;
    uint64_t stored_memory;
    uint64_t stored_ciphertext_size;

    size_t offset = 0;
    int file_descriptor;
    int status = VAULT_FAILURE;
    struct stat file_information;

    if (data != NULL) {
        vault_data_clear(data);
    }

    if (path == NULL ||
        master_password == NULL ||
        master_password[0] == '\0' ||
        data == NULL) {
        return VAULT_FAILURE;
    }

    file_descriptor = open(
        path,
        O_RDONLY | O_NOFOLLOW | O_CLOEXEC
    );

    if (file_descriptor < 0) {
        if (errno == ENOENT) {
            return VAULT_DOES_NOT_EXIST;
        }

        return VAULT_FAILURE;
    }

    if (fstat(file_descriptor, &file_information) != 0 ||
        !S_ISREG(file_information.st_mode) ||
                file_information.st_uid != geteuid() ||
        (file_information.st_mode & (S_IRWXG | S_IRWXO)) != 0 ||
        read_all(file_descriptor, header, sizeof header) != 0) {
        close(file_descriptor);
        return VAULT_FAILURE;
    }

    stored_ciphertext_size = load_u64_le(
        header + sizeof header - STORED_U64_SIZE
    );

    if (stored_ciphertext_size <
            1 + crypto_aead_xchacha20poly1305_ietf_ABYTES ||
        stored_ciphertext_size > sizeof ciphertext ||
        file_information.st_size !=
            (off_t)(sizeof header + stored_ciphertext_size) ||
        read_all(file_descriptor, ciphertext,
                 (size_t)stored_ciphertext_size) != 0) {
        close(file_descriptor);
        return VAULT_FAILURE;
    }

    if (close(file_descriptor) != 0) {
        return VAULT_FAILURE;
    }

    if (memcmp(
            header + offset,
            VAULT_MAGIC,
            VAULT_MAGIC_SIZE) != 0) {
        return VAULT_FAILURE;
    }

    offset += VAULT_MAGIC_SIZE;

    if (header[offset++] != VAULT_VERSION) {
        return VAULT_FAILURE;
    }

    if (header[offset++] !=
        (unsigned char) crypto_pwhash_ALG_ARGON2ID13) {
        return VAULT_FAILURE;
    }

    stored_operations = load_u64_le(header + offset);
    offset += STORED_U64_SIZE;

    stored_memory = load_u64_le(header + offset);
    offset += STORED_U64_SIZE;

    memcpy(salt, header + offset, sizeof salt);
    offset += sizeof salt;

    memcpy(nonce, header + offset, sizeof nonce);
    offset += sizeof nonce;

    if (stored_operations < crypto_pwhash_OPSLIMIT_MIN ||
        stored_operations > crypto_pwhash_OPSLIMIT_SENSITIVE ||
        stored_memory < crypto_pwhash_MEMLIMIT_MIN ||
        stored_memory > crypto_pwhash_MEMLIMIT_SENSITIVE ||
        stored_memory > SIZE_MAX) {
        return VAULT_FAILURE;
    }

    if (crypto_pwhash(
            key,
            sizeof key,
            master_password,
            strlen(master_password),
            salt,
            (unsigned long long) stored_operations,
            (size_t) stored_memory,
            crypto_pwhash_ALG_ARGON2ID13) != 0) {
        sodium_memzero(key, sizeof key);
        return VAULT_FAILURE;
    }

    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            payload,
            &payload_size,
            NULL,
            ciphertext,
            (size_t)stored_ciphertext_size,
            header,
            sizeof header,
            nonce,
            key) != 0) {
        status = VAULT_AUTH_FAILED;
        goto cleanup;
    }

    if (deserialize_vault_data(payload, (size_t)payload_size, data) != 0) {
        status = VAULT_FAILURE;
        goto cleanup;
    }

    status = VAULT_SUCCESS;

cleanup:
    sodium_memzero(payload, sizeof payload);
    sodium_memzero(key, sizeof key);

    if (status != VAULT_SUCCESS) {
        vault_data_clear(data);
    }

    return status;
}

static int replace_vault(
    const char *path,
    const char *master_password,
    const struct VaultData *data)
{
    char temporary_dir[4096];
    char temporary_file[4096];

    int length = snprintf(temporary_dir, sizeof temporary_dir,
                          "%s.tmp.XXXXXX", path);
    if (length < 0 || (size_t)length >= sizeof temporary_dir ||
        mkdtemp(temporary_dir) == NULL) {
        return VAULT_FAILURE;
    }

    length = snprintf(temporary_file, sizeof temporary_file,
                      "%s/vault", temporary_dir);
    if (length < 0 || (size_t)length >= sizeof temporary_file) {
        (void)rmdir(temporary_dir);
        return VAULT_FAILURE;
    }

    int status = vault_create(temporary_file, master_password, data);

    if (status == VAULT_SUCCESS && rename(temporary_file, path) != 0) {
        (void)unlink(temporary_file);
        status = VAULT_FAILURE;
    }

    (void)rmdir(temporary_dir);
    return status;
}

int vault_add_entry(
    const char *path,
    const char *master_password,
    const struct VaultRecord *entry)
{
    if (!record_is_valid(entry)) {
        return VAULT_FAILURE;
    }

    struct VaultData data = {0};
    int status = vault_unlock(path, master_password, &data);

    if (status == VAULT_SUCCESS) {
        if (data.count >= sizeof data.records / sizeof data.records[0]) {
            status = VAULT_FULL;
        } else {
            data.records[data.count++] = *entry;
            status = replace_vault(path, master_password, &data);
        }
    }

    vault_data_clear(&data);
    return status;
}

int vault_change_entry(
    const char *path,
    const char *master_password,
    unsigned int index,
    const struct VaultRecord *replacement)
{
    if (replacement != NULL && !record_is_valid(replacement)) {
        return VAULT_FAILURE;
    }

    struct VaultData data = {0};
    int status = vault_unlock(path, master_password, &data);

    if (status == VAULT_SUCCESS) {
        if (index >= data.count) {
            status = VAULT_FAILURE;
        } else {
            if (replacement != NULL) {
                data.records[index] = *replacement;
            } else {
                --data.count;
                for (unsigned int i = index; i < data.count; ++i) {
                    data.records[i] = data.records[i + 1];
                }
                vault_record_clear(&data.records[data.count]);
            }
            status = replace_vault(path, master_password, &data);
        }
    }

    vault_data_clear(&data);
    return status;
}

void vault_data_clear(struct VaultData *data)
{
    if (data != NULL) {
        sodium_memzero(data, sizeof *data);
    }
}
