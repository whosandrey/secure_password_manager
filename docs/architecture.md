# Architecture

The Linux CLI manages one local encrypted vault per working directory.
The Linux account supplies the ownership boundary, and the master password
authenticates access to the vault.

```mermaid
flowchart TD
    U[User] --> I[Terminal input]
    I --> M[CLI and operation dispatch]
    M --> V[Vault API and record validation]
    V --> C[libsodium key derivation and authenticated encryption]
    V --> F[Local encrypted vault]
    M --> L[Operation and outcome on stderr]
```

## Components

- `src/main.c` dispatches menu commands, checks directory ownership and
  permissions, holds a directory lock during the operation, and logs outcomes.
- `src/input.c` bounds terminal input and disables echo for password prompts
  when stdin is a terminal.
- `src/vault.c` authenticates and validates the vault, serializes up to 16 records,
  and creates or replaces the encrypted file.

## Data flow and trust boundaries

Terminal input and file contents are untrusted. The CLI bounds fields and
escapes ASCII control bytes when displaying service names and usernames.
Passwords stay masked. The process depends on Linux and libsodium.

The versioned file header contains the format and algorithm identifiers,
Argon2id parameters and salt, the nonce, and the ciphertext length.
The implementation bounds the parameters and checks the length before key
derivation. XChaCha20-Poly1305 authenticates the header as associated data.
Successful decryption verifies the master password and precedes parsing.
The derived key, master password and plaintext records stay in process memory
and sensitive buffers are explicitly cleared after use.

Updates encrypt a fresh vault in a temporary directory in the same filesystem
and replace the old vault with a rename after the new file is written and
synchronized. The advisory directory lock serializes cooperating CLI processes.
