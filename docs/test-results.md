# Test results

The final tests ran on Linux with GCC 15.2.0 and libsodium 1.0.18.

| Check | Result |
| --- | --- |
| Vault API suite | Passed. Records persist, updates replace the stored password, deletion preserves other records, invalid records and indexes are rejected, unsuitable permissions are rejected, and a failed unlock clears the output buffer. |
| CLI suite | Passed. Covers overlong input, masked viewing, invalid record numbers, wrong master passwords, updates, deletion, terminal escaping, reopening an empty vault and expected log events without fixture secrets. |
| AddressSanitizer and UndefinedBehaviorSanitizer | Both suites passed with no diagnostics. LeakSanitizer was disabled because it could not initialize in the runner. |
| Directory lock | Passed. With an exclusive lock held on the working directory, a competing create operation returned an error and created no vault. |

Run the normal suite with `make -B test`.

To rebuild and run both suites under the same sanitizer settings:

```bash
sanitizer_dir=$(mktemp -d)
ASAN_OPTIONS=detect_leaks=0 make test \
  TARGET="$sanitizer_dir/password-manager" \
  TEST_TARGET="$sanitizer_dir/test-vault" \
  CFLAGS='-std=c17 -Wall -Wextra -Wpedantic -g -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie'
```

The automated checks do not cover a second Linux account or power loss during
file replacement.
