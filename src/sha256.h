// Role: compute SHA-256 fingerprints, to recognize the content of a package.
// Receives: bytes, in as many times as needed.
// Produces: 64 hexadecimal digits.

#ifndef AZUR_SHA256_H
#define AZUR_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_TEXT_SIZE 65 // With the final '\0'.

typedef struct {
    uint32_t state[8];
    unsigned char block[64]; // Bytes not yet mixed into state.
    size_t block_length;
    uint64_t total; // Number of bytes received.
} Sha256;

void sha256_start(Sha256 *sha);
void sha256_add(Sha256 *sha, const void *bytes, size_t length);
void sha256_finish(Sha256 *sha, char text[SHA256_TEXT_SIZE]);

#endif
