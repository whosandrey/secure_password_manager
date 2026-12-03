# Secure Password Manager

Semester project for ICS0022 Secure Programming at TalTech, autumn 2026.

This C17 application stores up to 16 credentials in an encrypted local vault.
It is an educational project for Linux.

## Build and test

On Debian or Ubuntu, install the build dependencies:

```bash
sudo apt install build-essential libsodium-dev pkg-config
make
make test
```

`make test` runs API and CLI tests in temporary directories. The test data is
synthetic. Use `make sanitize` to build the CLI with AddressSanitizer and
UndefinedBehaviorSanitizer, and `make clean` to remove generated binaries.

## User manual

Run `make run` from the repository directory. To keep demo data separate, start
`build/password-manager` by its absolute path from a private working directory.
The application uses `passwords.vault` in the working directory. The directory
must belong to the current user and must have group and other write permissions
disabled.

| Option | Operation |
| --- | --- |
| 1 | Create a vault. Enter and confirm a master password, then enter one or more credentials. |
| 2 | Unlock the vault and list entries. The service and username are visible, and the password is masked. |
| 3 | Exit. |
| 4 | Add a credential to an existing vault. |
| 5 | View an individual entry after entering the master password and selecting its number. The password stays masked. |
| 6 | Select a record and enter its replacement service, username and password. |
| 7 | Select and delete a record. Double-check the number before submitting it. |

The program performs one operation per invocation. Use the current numbers
shown by the program because deletion can change the numbering. Password input
is hidden in an interactive terminal. Input lengths are measured in bytes.
Service and username each allow 1–63 bytes, credential passwords 1–127 bytes,
and the master password 1–255 bytes. There is no master-password recovery.
Deletion removes the record from the current vault. Older backups can still
contain it.

## Design and test results

- [Current architecture](docs/architecture.md)
- [Threat model](docs/threat-model.md)
- [Checkpoint 2 progress](docs/checkpoint-2-progress.md)
- [Checkpoint 3 report draft](docs/checkpoint-3-report.md)
- [Final report](docs/final-report.docx)
- [Test results](docs/test-results.md)

*ChatGPT by OpenAI assisted with unfamiliar terms, English and Markdown in the
original README, and with implementation, tests and documentation for the final
submission.*
