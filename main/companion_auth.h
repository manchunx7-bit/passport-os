// Companion UDP 33334 pairing and request authentication (protocol v1).
//
// Pairing (plain JSON, the only ops besides "discover" accepted unsigned):
//   pair_begin  {cid, pub, name}  -> device makes an X25519 key, shows a
//               6-digit code for kPairTtlMs and replies {pub, ttl}.
//   pair_finish {cid, proof}      -> proof = HMAC(S, "PPv1-proof" | code | T)
//               where S = X25519 shared secret, T = cid | pc_pub | dev_pub.
//               On success the 32-byte key K = HMAC(S, "PPv1-key" | code | T)
//               is stored and the reply carries confirm = HMAC(K, "PPv1-confirm" | T).
//
// Every other request is wrapped in a binary envelope:
//   [0]      0xA5
//   [1..8]   cid
//   [9..16]  device boot nonce (from "discover"; changes on every boot)
//   [17..24] counter, uint64 little endian, strictly fresh per sender
//   [25..40] HMAC(K, "PPv1-req" | bytes[0..25) | inner)[0..16)
//   [41..]   inner: the original JSON request or 0xA1 avatar chunk
//
// The channel is authenticated, not encrypted: it stops other LAN hosts from
// controlling the device, opening the mic or capturing the screen.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace companion_auth {

constexpr uint8_t kEnvelopeMagic = 0xA5;
constexpr size_t kCidBytes = 8;
constexpr size_t kNonceBytes = 8;
constexpr size_t kCtrBytes = 8;
constexpr size_t kMacBytes = 16;
constexpr size_t kSignedHeaderBytes = 1 + kCidBytes + kNonceBytes + kCtrBytes;  // 25
constexpr size_t kHeaderBytes = kSignedHeaderBytes + kMacBytes;                 // 41
constexpr size_t kKeyBytes = 32;
constexpr size_t kPubBytes = 32;
constexpr size_t kSlots = 3;
constexpr size_t kNameMax = 21;  // 20 visible chars + NUL
constexpr int64_t kPairTtlMs = 60000;
constexpr int64_t kPairCooldownMs = 30000;
constexpr int kPairAttempts = 3;

enum class Verdict { Ok, Malformed, StaleSession, Unpaired, BadMac, Replay };

struct Verified {
    const uint8_t *inner;
    size_t inner_len;
    int slot;
};

const uint8_t *boot_nonce();
bool is_known(const uint8_t cid[kCidBytes]);
size_t paired_count();

// replay_floor receives the highest accepted counter when the verdict is Replay.
Verdict verify(const uint8_t *pkt, size_t len, Verified *out, uint64_t *replay_floor);

// Returns nullptr on success, otherwise an error code for the JSON reply.
// *fresh is true when a new code was generated (false for an idempotent retry).
const char *pair_begin(const uint8_t cid[kCidBytes], const uint8_t pc_pub[kPubBytes],
                       const char *name, int64_t now_ms,
                       uint8_t dev_pub_out[kPubBytes], uint32_t *code_out, bool *fresh,
                       int64_t *retry_after_ms);
// attempts_left is set on "bad_code"; 0 means the pairing was cancelled.
const char *pair_finish(const uint8_t cid[kCidBytes], const uint8_t proof[32], int64_t now_ms,
                        uint8_t confirm_out[32], int *attempts_left);
bool pair_pending(int64_t now_ms);
// Name of the PC in the current pairing (sanitized ASCII), "" if none.
const char *pair_name();

bool voice_lease(int slot, uint32_t ip, int64_t now_ms, const uint8_t challenge[16],
                 uint8_t salt_out[16]);
bool unpair(int slot);
bool clear_all();

// Shared derivations, exposed for interop tests.
bool derive_pairing(const uint8_t shared[32], const char code[6], const uint8_t cid[kCidBytes],
                    const uint8_t pc_pub[kPubBytes], const uint8_t dev_pub[kPubBytes],
                    uint8_t proof_out[32], uint8_t key_out[kKeyBytes], uint8_t confirm_out[32]);
bool compute_mac(const uint8_t key[kKeyBytes], const uint8_t *signed_header,
                 const uint8_t *inner, size_t inner_len, uint8_t mac_out[kMacBytes]);

// Host tests only: forget RAM state so the store is reloaded.
void reset_for_test();

}  // namespace companion_auth
