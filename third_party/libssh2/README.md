# libssh2

The SSH library the device's terminal uses (`port/components/libssh2`, on
ESP-IDF's mbedTLS). The simulator does not use this copy: it links the
system's libssh2 on OpenSSL.

## Which revision

Commit `3f396ffa5c60989b831d0444755e247d752baef5` (2026-11-06), the head
of libssh2 pull request 2284, "mbedtls: try using PSA API"
(https://github.com/libssh2/libssh2/pull/2284, branch `mbed44` of
`vszakats/libssh2`). It is not merged. ESP-IDF v6.1.1 ships mbedTLS 4.1.1,
whose public API has no RSA, ECDH or ECDSA functions outside PSA; libssh2
1.11.1 and its master branch (to 2026-11-18) still call them and do not
compile against it, and that pull request moves the mbedTLS backend to PSA.
The copy is kept here rather than fetched, so that the build does not
depend on a branch that may be rebased. Move to a libssh2 release once one
has the change.

With the mbedTLS backend there is no Ed25519: no `ssh-ed25519` keys and no
`curve25519-sha256` key exchange. The device logs in with ECDSA or RSA keys.

## What is here

| Path | Contents |
|---|---|
| `include/` | libssh2's public headers, unmodified |
| `src/` | libssh2's sources, without the other crypto backends (`openssl.*`, `wincng.*`, `libgcrypt.*`, `os400qc3.*`) and without the build files; three changes, below |
| `COPYING` | The licence |

**The changes**, each marked "ESPuur200" in `src/mbedtls.h` or `src/mbedtls.c`.
The pull request's PSA code had only been tried as far as the key exchange;
these are what a login with a key needed.

1. `ssh2_curve_type`'s values are the curves' sizes in bits (256, 384,
   521). The pull request left them as mbedTLS's group ids
   (`MBEDTLS_ECP_DP_SECP256R1` and so on), while its PSA code passes them to
   `psa_set_key_bits` and compares them with key sizes, so every ECDH key
   exchange and ECDSA key failed ("Unable to create private key").
2. `ssh2_ecdsa_sign` returns the signature as SSH writes it, mpint r then
   mpint s. The pull request returned PSA's raw r || s (it was marked
   "FIXME"), which the server refuses.
3. Private keys (ECDSA and RSA) are imported into PSA with the algorithm
   they sign with (`psa_set_key_algorithm`). Without one, PSA permits no
   use of the key, so every signature failed and libssh2 reported
   "Callback returned error", as a wrong passphrase does.

To update: take the same files from the new revision, check for each
change whether the pull request has made it, redo the ones it has not, and
change the commit above and the source list in
`port/components/libssh2/CMakeLists.txt` if files were added or removed.

## Licence

BSD 3-clause; see `COPYING`.
