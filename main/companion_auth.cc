#include "companion_auth.h"

#include "companion_auth_port.h"

#include <cstring>
#include <new>
#include <mutex>
#include "companion_voice_auth.h"

namespace companion_auth {
namespace {

constexpr uint8_t kStoreVersion = 1;
constexpr char kLabelReq[] = "PPv1-req";
constexpr char kLabelProof[] = "PPv1-proof";
constexpr char kLabelKey[] = "PPv1-key";
constexpr char kLabelConfirm[] = "PPv1-confirm";

struct StoredSlot {
    uint8_t used;
    uint8_t reserved[3];
    uint32_t seq;
    uint8_t cid[kCidBytes];
    uint8_t key[kKeyBytes];
    char name[24];
};

struct StoredBlob {
    uint8_t version;
    uint8_t reserved[3];
    uint32_t next_seq;
    StoredSlot slots[kSlots];
};

struct ReplayWindow {
    uint64_t hi;
    uint64_t bits;
};

struct Pending {
    uint8_t attempts;
    uint8_t cid[kCidBytes];
    uint8_t pc_pub[kPubBytes];
    uint8_t dev_pub[kPubBytes];
    uint8_t shared[32];
    char code[6];
    char name[kNameMax];
    uint32_t code_value;
    int64_t expires_ms;
};

bool s_loaded = false;
StoredBlob s_store{};
ReplayWindow s_windows[kSlots]{};
uint8_t s_nonce[kNonceBytes]{};
bool s_nonce_ready = false;
Pending *s_pending = nullptr;  // heap only while a pairing is open
int64_t s_cooldown_until_ms = 0;

void wipe(void *p, size_t n) {
    volatile uint8_t *v = static_cast<volatile uint8_t *>(p);
    while (n--) *v++ = 0;
}

bool equal_ct(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    return diff == 0;
}

uint64_t read_le64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}

void ensure_loaded() {
    if (s_loaded) return;
    s_loaded = true;
    StoredBlob blob{};
    if (cauth_store_load(&blob, sizeof(blob)) && blob.version == kStoreVersion) {
        s_store = blob;
        for (auto &slot : s_store.slots) {
            if (slot.used != 1) wipe(&slot, sizeof(slot));
            slot.name[sizeof(slot.name) - 1] = '\0';
        }
    } else {
        std::memset(&s_store, 0, sizeof(s_store));
        s_store.version = kStoreVersion;
    }
    wipe(&blob, sizeof(blob));
    std::memset(s_windows, 0, sizeof(s_windows));
}

int find_slot(const uint8_t cid[kCidBytes]) {
    ensure_loaded();
    for (size_t i = 0; i < kSlots; ++i) {
        if (s_store.slots[i].used == 1 &&
            std::memcmp(s_store.slots[i].cid, cid, kCidBytes) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool save_store() {
    return cauth_store_save(&s_store, sizeof(s_store));
}

void cancel_pending() {
    if (!s_pending) return;
    wipe(s_pending, sizeof(*s_pending));
    delete s_pending;
    s_pending = nullptr;
}

void sanitize_name(const char *src, char *dst) {
    size_t n = 0;
    if (src) {
        for (const char *p = src; *p && n + 1 < kNameMax; ++p) {
            const char c = *p;
            const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ' ';
            if (ok) dst[n++] = c;
        }
    }
    dst[n] = '\0';
}

bool random_code(uint32_t *out) {
    // Rejection sampling keeps the 6 digits uniform.
    for (int i = 0; i < 8; ++i) {
        uint8_t r[4];
        if (!cauth_random(r, sizeof(r))) return false;
        const uint32_t v = static_cast<uint32_t>(r[0]) | (static_cast<uint32_t>(r[1]) << 8) |
                           (static_cast<uint32_t>(r[2]) << 16) | (static_cast<uint32_t>(r[3]) << 24);
        if (v < 4294000000u) {
            *out = v % 1000000u;
            return true;
        }
    }
    return false;
}

bool all_zero(const uint8_t *p, size_t n) {
    uint8_t acc = 0;
    for (size_t i = 0; i < n; ++i) acc |= p[i];
    return acc == 0;
}

}  // namespace

const uint8_t *boot_nonce() {
    if (!s_nonce_ready) {
        if (!cauth_random(s_nonce, sizeof(s_nonce))) std::memset(s_nonce, 0x5A, sizeof(s_nonce));
        s_nonce_ready = true;
    }
    return s_nonce;
}

bool is_known(const uint8_t cid[kCidBytes]) {
    return find_slot(cid) >= 0;
}

size_t paired_count() {
    ensure_loaded();
    size_t n = 0;
    for (const auto &slot : s_store.slots) n += slot.used == 1 ? 1 : 0;
    return n;
}

// Voice workers share a short-lived derived key, never the mutable pairing store.
namespace {
std::mutex voice_mutex;
struct VoiceLease {
    int slot;
    uint32_t ip, tx, rx;
    int64_t expires;
    uint8_t challenge[16], salt[16], key[32];
} voice{};

void revoke_voice(int slot) {
    std::lock_guard<std::mutex> lock(voice_mutex);
    if (slot < 0 || voice.slot == slot) wipe(&voice, sizeof(voice));
}

bool voice_tag(char direction, const uint8_t *packet, size_t n, uint8_t tag[32]) {
    const CauthPart parts[] = {{&direction, 1}, {packet, n}};
    return cauth_hmac_sha256(voice.key, sizeof(voice.key), parts, 2, tag);
}
} // namespace

bool voice_lease(int slot, uint32_t ip, int64_t now_ms, const uint8_t challenge[16],
                 uint8_t salt_out[16]) {
    if (slot < 0 || slot >= static_cast<int>(kSlots) || !s_store.slots[slot].used || !ip) return false;
    std::lock_guard<std::mutex> lock(voice_mutex);
    const bool same = voice.slot == slot && voice.ip == ip && voice.expires > now_ms;
    if (voice.expires > now_ms && !same) return false; // keep the active PC's lease
    if (!same || std::memcmp(challenge, voice.challenge, 16)) {
        wipe(&voice, sizeof(voice));
        if (!cauth_random(voice.salt, 16)) return false;
        const CauthPart parts[] = {{"PP-voice-v1", 11}, {boot_nonce(), kNonceBytes},
                                   {challenge, 16}, {voice.salt, 16}};
        if (!cauth_hmac_sha256(s_store.slots[slot].key, kKeyBytes, parts, 4, voice.key)) return false;
        voice.slot = slot;
        voice.ip = ip;
        std::memcpy(voice.challenge, challenge, 16);
    }
    voice.expires = now_ms + 12000;
    std::memcpy(salt_out, voice.salt, 16);
    return true;
}

extern "C" int voice_auth_active(uint32_t ip, int64_t now_ms) {
    std::lock_guard<std::mutex> lock(voice_mutex);
    return voice.ip == ip && voice.expires > now_ms;
}

extern "C" size_t voice_auth_seal(uint32_t ip, int64_t now_ms, uint8_t *packet, size_t n, size_t cap) {
    std::lock_guard<std::mutex> lock(voice_mutex);
    if (!n || n > cap || cap - n < VOICE_AUTH_TRAILER || ip != voice.ip ||
        now_ms >= voice.expires || voice.tx == UINT32_MAX) return 0;
    const uint32_t ctr = ++voice.tx;
    for (int i = 0; i < 4; ++i) packet[n+i] = static_cast<uint8_t>(ctr >> (8*i));
    uint8_t tag[32];
    if (!voice_tag('D', packet, n+4, tag)) return 0;
    std::memcpy(packet+n+4, tag, 16);
    return n + VOICE_AUTH_TRAILER;
}

extern "C" size_t voice_auth_open(uint32_t ip, int64_t now_ms, const uint8_t *packet, size_t n) {
    std::lock_guard<std::mutex> lock(voice_mutex);
    if (n <= VOICE_AUTH_TRAILER || ip != voice.ip || now_ms >= voice.expires) return 0;
    const size_t payload = n - VOICE_AUTH_TRAILER;
    uint32_t ctr = 0;
    for (int i = 0; i < 4; ++i) ctr |= static_cast<uint32_t>(packet[payload+i]) << (8*i);
    uint8_t tag[32];
    if (ctr <= voice.rx || !voice_tag('P', packet, n-16, tag) || !equal_ct(tag, packet+n-16, 16)) return 0;
    voice.rx = ctr;
    return payload;
}

bool compute_mac(const uint8_t key[kKeyBytes], const uint8_t *signed_header,
                 const uint8_t *inner, size_t inner_len, uint8_t mac_out[kMacBytes]) {
    const CauthPart parts[] = {
        {kLabelReq, sizeof(kLabelReq) - 1},
        {signed_header, kSignedHeaderBytes},
        {inner, inner_len},
    };
    uint8_t full[32];
    const bool ok = cauth_hmac_sha256(key, kKeyBytes, parts, 3, full);
    if (ok) std::memcpy(mac_out, full, kMacBytes);
    wipe(full, sizeof(full));
    return ok;
}

Verdict verify(const uint8_t *pkt, size_t len, Verified *out, uint64_t *replay_floor) {
    if (!pkt || !out || len <= kHeaderBytes || pkt[0] != kEnvelopeMagic) return Verdict::Malformed;
    const uint8_t *cid = pkt + 1;
    const uint8_t *nonce = pkt + 1 + kCidBytes;
    const uint8_t *ctr_p = nonce + kNonceBytes;
    const uint8_t *mac = pkt + kSignedHeaderBytes;
    if (std::memcmp(nonce, boot_nonce(), kNonceBytes) != 0) return Verdict::StaleSession;
    const int slot = find_slot(cid);
    if (slot < 0) return Verdict::Unpaired;

    uint8_t expect[kMacBytes];
    if (!compute_mac(s_store.slots[slot].key, pkt, pkt + kHeaderBytes, len - kHeaderBytes, expect) ||
        !equal_ct(expect, mac, kMacBytes)) {
        return Verdict::BadMac;
    }

    // 64-entry sliding window: tolerates reordering, rejects replays.
    const uint64_t ctr = read_le64(ctr_p);
    ReplayWindow &w = s_windows[slot];
    if (ctr == 0) return Verdict::Replay;
    if (ctr > w.hi) {
        const uint64_t shift = ctr - w.hi;
        w.bits = shift >= 64 ? 0 : (w.bits << shift);
        w.bits |= 1;
        w.hi = ctr;
    } else {
        const uint64_t d = w.hi - ctr;
        if (d >= 64 || (w.bits & (1ULL << d))) {
            if (replay_floor) *replay_floor = w.hi;
            return Verdict::Replay;
        }
        w.bits |= 1ULL << d;
    }
    out->inner = pkt + kHeaderBytes;
    out->inner_len = len - kHeaderBytes;
    out->slot = slot;
    return Verdict::Ok;
}

bool pair_pending(int64_t now_ms) {
    if (s_pending && now_ms >= s_pending->expires_ms) cancel_pending();
    return s_pending != nullptr;
}

const char *pair_name() {
    return s_pending ? s_pending->name : "";
}

const char *pair_begin(const uint8_t cid[kCidBytes], const uint8_t pc_pub[kPubBytes],
                       const char *name, int64_t now_ms,
                       uint8_t dev_pub_out[kPubBytes], uint32_t *code_out, bool *fresh,
                       int64_t *retry_after_ms) {
    if (!cid || !pc_pub || !dev_pub_out || !code_out || !fresh) return "bad_args";
    *fresh = false;
    if (pair_pending(now_ms)) {
        if (std::memcmp(s_pending->cid, cid, kCidBytes) == 0 &&
            std::memcmp(s_pending->pc_pub, pc_pub, kPubBytes) == 0) {
            std::memcpy(dev_pub_out, s_pending->dev_pub, kPubBytes);
            *code_out = s_pending->code_value;
            return nullptr;  // lost-reply retry: same code, same key
        }
        if (retry_after_ms) *retry_after_ms = s_pending->expires_ms - now_ms;
        return "pair_busy";
    }
    if (now_ms < s_cooldown_until_ms) {
        if (retry_after_ms) *retry_after_ms = s_cooldown_until_ms - now_ms;
        return "pair_cooldown";
    }
    if (all_zero(pc_pub, kPubBytes)) return "bad_pub";

    static const uint8_t kBase[32] = {9};
    Pending *p = new (std::nothrow) Pending{};
    if (!p) return "oom";
    uint8_t priv[32];
    bool ok = cauth_random(priv, sizeof(priv)) &&
              cauth_x25519(priv, kBase, p->dev_pub) &&
              cauth_x25519(priv, pc_pub, p->shared) &&
              random_code(&p->code_value);
    wipe(priv, sizeof(priv));
    const char *err = !ok ? "crypto_failed"
                    : all_zero(p->shared, sizeof(p->shared)) ? "bad_pub"  // low-order point
                    : nullptr;
    if (err) {
        wipe(p, sizeof(*p));
        delete p;
        return err;
    }
    uint32_t v = p->code_value;
    for (int i = 5; i >= 0; --i) {
        p->code[i] = static_cast<char>('0' + v % 10);
        v /= 10;
    }
    std::memcpy(p->cid, cid, kCidBytes);
    std::memcpy(p->pc_pub, pc_pub, kPubBytes);
    sanitize_name(name, p->name);
    p->expires_ms = now_ms + kPairTtlMs;
    s_pending = p;

    std::memcpy(dev_pub_out, p->dev_pub, kPubBytes);
    *code_out = p->code_value;
    *fresh = true;
    return nullptr;
}

bool derive_pairing(const uint8_t shared[32], const char code[6], const uint8_t cid[kCidBytes],
                    const uint8_t pc_pub[kPubBytes], const uint8_t dev_pub[kPubBytes],
                    uint8_t proof_out[32], uint8_t key_out[kKeyBytes], uint8_t confirm_out[32]) {
    const CauthPart proof_parts[] = {
        {kLabelProof, sizeof(kLabelProof) - 1}, {code, 6},
        {cid, kCidBytes}, {pc_pub, kPubBytes}, {dev_pub, kPubBytes},
    };
    const CauthPart key_parts[] = {
        {kLabelKey, sizeof(kLabelKey) - 1}, {code, 6},
        {cid, kCidBytes}, {pc_pub, kPubBytes}, {dev_pub, kPubBytes},
    };
    const CauthPart confirm_parts[] = {
        {kLabelConfirm, sizeof(kLabelConfirm) - 1},
        {cid, kCidBytes}, {pc_pub, kPubBytes}, {dev_pub, kPubBytes},
    };
    return cauth_hmac_sha256(shared, 32, proof_parts, 5, proof_out) &&
           cauth_hmac_sha256(shared, 32, key_parts, 5, key_out) &&
           cauth_hmac_sha256(key_out, kKeyBytes, confirm_parts, 4, confirm_out);
}

const char *pair_finish(const uint8_t cid[kCidBytes], const uint8_t proof[32], int64_t now_ms,
                        uint8_t confirm_out[32], int *attempts_left) {
    if (!cid || !proof || !confirm_out) return "bad_args";
    if (!pair_pending(now_ms)) return "no_pairing";
    if (std::memcmp(s_pending->cid, cid, kCidBytes) != 0) return "pair_busy";

    uint8_t expect[32];
    uint8_t key[kKeyBytes];
    if (!derive_pairing(s_pending->shared, s_pending->code, s_pending->cid,
                        s_pending->pc_pub, s_pending->dev_pub, expect, key, confirm_out)) {
        wipe(expect, sizeof(expect));
        wipe(key, sizeof(key));
        return "crypto_failed";
    }
    if (!equal_ct(expect, proof, 32)) {
        wipe(expect, sizeof(expect));
        wipe(key, sizeof(key));
        wipe(confirm_out, 32);
        s_pending->attempts++;
        const int left = kPairAttempts - s_pending->attempts;
        if (attempts_left) *attempts_left = left > 0 ? left : 0;
        if (left <= 0) {
            cancel_pending();
            s_cooldown_until_ms = now_ms + kPairCooldownMs;
        }
        return "bad_code";
    }
    wipe(expect, sizeof(expect));

    ensure_loaded();
    int slot = find_slot(cid);
    if (slot < 0) {
        for (size_t i = 0; i < kSlots && slot < 0; ++i) {
            if (s_store.slots[i].used != 1) slot = static_cast<int>(i);
        }
    }
    if (slot < 0) {  // evict the oldest pairing
        slot = 0;
        for (size_t i = 1; i < kSlots; ++i) {
            if (s_store.slots[i].seq < s_store.slots[slot].seq) slot = static_cast<int>(i);
        }
    }
    const StoredSlot previous = s_store.slots[slot];
    StoredSlot &dst = s_store.slots[slot];
    wipe(&dst, sizeof(dst));
    dst.used = 1;
    dst.seq = ++s_store.next_seq;
    std::memcpy(dst.cid, cid, kCidBytes);
    std::memcpy(dst.key, key, kKeyBytes);
    std::memcpy(dst.name, s_pending->name, sizeof(s_pending->name));
    wipe(key, sizeof(key));
    if (!save_store()) {
        dst = previous;
        wipe(confirm_out, 32);
        cancel_pending();
        return "save_failed";
    }
    revoke_voice(slot);
    s_windows[slot] = ReplayWindow{};
    cancel_pending();
    s_cooldown_until_ms = 0;
    return nullptr;
}

bool unpair(int slot) {
    ensure_loaded();
    if (slot < 0 || slot >= static_cast<int>(kSlots) || s_store.slots[slot].used != 1) return false;
    const StoredSlot previous = s_store.slots[slot];
    wipe(&s_store.slots[slot], sizeof(StoredSlot));
    if (!save_store()) {
        s_store.slots[slot] = previous;
        return false;
    }
    revoke_voice(slot);
    s_windows[slot] = ReplayWindow{};
    return true;
}

bool clear_all() {
    revoke_voice(-1);
    ensure_loaded();
    cancel_pending();
    wipe(&s_store, sizeof(s_store));
    s_store.version = kStoreVersion;
    std::memset(s_windows, 0, sizeof(s_windows));
    return cauth_store_erase();
}

void reset_for_test() {
    revoke_voice(-1);
    s_loaded = false;
    wipe(&s_store, sizeof(s_store));
    std::memset(s_windows, 0, sizeof(s_windows));
    cancel_pending();
    s_cooldown_until_ms = 0;
    s_nonce_ready = false;
}

}  // namespace companion_auth
