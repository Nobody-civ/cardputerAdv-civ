// SHA-512 and Ed25519 (RFC 8032), compact portable C++. Adapted from the public-domain
// TweetNaCl algorithm structure; constants are generated, and the whole thing is
// checked against RFC 8032 and Python `cryptography` signatures in the test suite.
//
// On the device only ed25519_verify() is used. Signing exists for tests/tools: the
// private key never ships in the app.
#pragma once
#include <cstddef>
#include <cstdint>

namespace cz {

void sha512(const uint8_t* data, size_t n, uint8_t out[64]);

// True only if `sig` is a valid Ed25519 signature of msg under pk. Rejects non-canonical S.
bool ed25519_verify(const uint8_t sig[64], const uint8_t* msg, size_t n, const uint8_t pk[32]);

// Tests / tools only.
void ed25519_pubkey(const uint8_t seed[32], uint8_t pk[32]);
void ed25519_sign(uint8_t sig[64], const uint8_t* msg, size_t n, const uint8_t seed[32]);

}  // namespace cz
