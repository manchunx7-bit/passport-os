// Host tests for companion_auth: pairing state machine, envelope checks,
// replay window, persistence and PC interop vectors (companion/pairing.py).
#include "companion_auth.h"
#include "companion_voice_auth.h"
#include "companion_auth_port_mock.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace companion_auth;

namespace {

std::vector<uint8_t> unhex(const char *h) {
    std::vector<uint8_t> out;
    for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
        unsigned v = 0;
        std::sscanf(h + i, "%2x", &v);
        out.push_back(static_cast<uint8_t>(v));
    }
    return out;
}

std::string hex(const uint8_t *p, size_t n) {
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(b, sizeof(b), "%02x", p[i]);
        s += b;
    }
    return s;
}

const uint8_t kBase[32] = {9};

struct Pc {
    uint8_t cid[kCidBytes];
    uint8_t priv[32];
    uint8_t pub[32];
    uint8_t key[32];
};

Pc make_pc(uint8_t tag) {
    Pc pc{};
    for (size_t i = 0; i < kCidBytes; ++i) pc.cid[i] = static_cast<uint8_t>(tag + i);
    for (size_t i = 0; i < 32; ++i) pc.priv[i] = static_cast<uint8_t>(tag * 7 + i * 13);
    assert(cauth_x25519(pc.priv, kBase, pc.pub));
    return pc;
}

std::string code_str(uint32_t code) {
    char b[8];
    std::snprintf(b, sizeof(b), "%06u", code);
    return b;
}

// Runs a full pairing for pc at time t; returns true on success.
bool pair(Pc &pc, int64_t t, const char *name = "DESKTOP-1") {
    uint8_t dev_pub[32];
    uint32_t code = 0;
    bool fresh = false;
    int64_t retry = 0;
    if (pair_begin(pc.cid, pc.pub, name, t, dev_pub, &code, &fresh, &retry)) return false;
    uint8_t shared[32], proof[32], confirm_pc[32], confirm_dev[32];
    assert(cauth_x25519(pc.priv, dev_pub, shared));
    assert(derive_pairing(shared, code_str(code).c_str(), pc.cid, pc.pub, dev_pub, proof, pc.key, confirm_pc));
    int left = -1;
    if (pair_finish(pc.cid, proof, t + 1000, confirm_dev, &left)) return false;
    assert(std::memcmp(confirm_pc, confirm_dev, 32) == 0);
    return true;
}

std::vector<uint8_t> envelope(const Pc &pc, uint64_t ctr, const std::string &inner,
                              const uint8_t *nonce = nullptr) {
    std::vector<uint8_t> pkt(kHeaderBytes + inner.size());
    pkt[0] = kEnvelopeMagic;
    std::memcpy(&pkt[1], pc.cid, kCidBytes);
    std::memcpy(&pkt[1 + kCidBytes], nonce ? nonce : boot_nonce(), kNonceBytes);
    for (int i = 0; i < 8; ++i) pkt[17 + i] = static_cast<uint8_t>(ctr >> (8 * i));
    std::memcpy(&pkt[kHeaderBytes], inner.data(), inner.size());
    assert(compute_mac(pc.key, pkt.data(), &pkt[kHeaderBytes], inner.size(), &pkt[kSignedHeaderBytes]));
    return pkt;
}

Verdict check(const std::vector<uint8_t> &pkt, uint64_t *floor = nullptr) {
    Verified v{};
    uint64_t f = 0;
    const Verdict r = verify(pkt.data(), pkt.size(), &v, &f);
    if (floor) *floor = f;
    if (r == Verdict::Ok) {
        assert(v.inner == pkt.data() + kHeaderBytes);
        assert(v.inner_len == pkt.size() - kHeaderBytes);
    }
    return r;
}

void fresh_device(uint64_t seed = 42) {
    mock_auth_wipe_store();
    mock_auth_fail_save(false);
    mock_auth_seed(seed);
    reset_for_test();
}

void test_primitives_match_rfc() {
    auto s = unhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4");
    auto u = unhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c");
    uint8_t out[32];
    assert(cauth_x25519(s.data(), u.data(), out));
    assert(hex(out, 32) == "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");

    const char *key = "Jefe";
    const char *msg = "what do ya want for nothing?";
    CauthPart parts[] = {{msg, 10}, {msg + 10, std::strlen(msg) - 10}};
    assert(cauth_hmac_sha256(reinterpret_cast<const uint8_t *>(key), 4, parts, 2, out));
    assert(hex(out, 32) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
}

void test_interop_vectors_match_python_client() {
    // Same inputs as companion/tests (RFC 7748 6.1 keys).
    auto a = unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    auto b = unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    uint8_t pc_pub[32], dev_pub[32], shared[32];
    assert(cauth_x25519(a.data(), kBase, pc_pub));
    assert(cauth_x25519(b.data(), kBase, dev_pub));
    assert(cauth_x25519(a.data(), dev_pub, shared));
    assert(hex(shared, 32) == "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    const uint8_t cid[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t proof[32], key[32], confirm[32];
    assert(derive_pairing(shared, "042137", cid, pc_pub, dev_pub, proof, key, confirm));
    assert(hex(proof, 32) == "a820b78ae084933a382de38ebf7ac8924d9578419e3cc6352afeea87297d5de2");
    assert(hex(key, 32) == "6f4754ac38c8d03f0ab6b0964f9d64721085a22fa20ba1a830d7a327aa6fa800");
    assert(hex(confirm, 32) == "289a198d5313134c6eb6ec4e870c138ba3e87624c1049fcde38ee87d2c82ee07");

    auto header = unhex("a50102030405060708101112131415161787d6120000000000");
    assert(header.size() == kSignedHeaderBytes);
    const std::string inner = "{\"id\":7,\"op\":\"status\"}";
    uint8_t mac[kMacBytes];
    assert(compute_mac(key, header.data(), reinterpret_cast<const uint8_t *>(inner.data()), inner.size(), mac));
    assert(hex(mac, kMacBytes) == "db908d3b363b9ae5d1f641fb1a274fd4");
}

void test_pairing_and_envelope_checks() {
    fresh_device();
    Pc pc = make_pc(0x10);
    assert(paired_count() == 0 && !is_known(pc.cid));
    assert(check(envelope(pc, 5, "{\"op\":\"status\"}")) == Verdict::Unpaired);
    assert(pair(pc, 1000));
    assert(paired_count() == 1 && is_known(pc.cid));
    assert(mock_auth_has_store());

    assert(check(envelope(pc, 1000, "{\"op\":\"status\"}")) == Verdict::Ok);
    uint64_t floor = 0;
    assert(check(envelope(pc, 1000, "{\"op\":\"status\"}"), &floor) == Verdict::Replay);
    assert(floor == 1000);
    assert(check(envelope(pc, 999, "{}")) == Verdict::Ok);       // reordered, inside window
    assert(check(envelope(pc, 999, "{}")) == Verdict::Replay);
    assert(check(envelope(pc, 1000 - 64, "{}")) == Verdict::Replay);  // outside window
    assert(check(envelope(pc, 0, "{}")) == Verdict::Replay);
    assert(check(envelope(pc, 5000, "{}")) == Verdict::Ok);      // big jump clears window
    assert(check(envelope(pc, 4990, "{}")) == Verdict::Ok);

    auto tampered = envelope(pc, 6000, "{\"op\":\"bg_mic\",\"active\":true}");
    tampered.back() ^= 1;
    assert(check(tampered) == Verdict::BadMac);
    // A rejected MAC must not advance the window.
    assert(check(envelope(pc, 6000, "{\"op\":\"bg_mic\",\"active\":true}")) == Verdict::Ok);

    auto ctr_tampered = envelope(pc, 7000, "{}");
    ctr_tampered[17] ^= 0x01;
    assert(check(ctr_tampered) == Verdict::BadMac);

    const uint8_t other_nonce[8] = {9, 9, 9, 9, 9, 9, 9, 9};
    assert(check(envelope(pc, 8000, "{}", other_nonce)) == Verdict::StaleSession);

    std::vector<uint8_t> short_pkt(kHeaderBytes, 0);
    short_pkt[0] = kEnvelopeMagic;
    assert(check(short_pkt) == Verdict::Malformed);

    Pc wrong_key = pc;
    wrong_key.key[0] ^= 0xFF;
    assert(check(envelope(wrong_key, 9000, "{}")) == Verdict::BadMac);
}

void test_reboot_changes_nonce_and_keeps_pairing() {
    fresh_device(7);
    Pc pc = make_pc(0x20);
    assert(pair(pc, 0));
    uint8_t old_nonce[8];
    std::memcpy(old_nonce, boot_nonce(), 8);
    auto captured = envelope(pc, 100, "{\"op\":\"bg_mic\",\"active\":true}");
    assert(check(captured) == Verdict::Ok);

    mock_auth_seed(99);
    reset_for_test();  // reboot: RAM gone, store reloaded
    assert(std::memcmp(old_nonce, boot_nonce(), 8) != 0);
    assert(check(captured) == Verdict::StaleSession);  // replay across reboot refused
    assert(is_known(pc.cid));
    assert(check(envelope(pc, 1, "{}")) == Verdict::Ok);  // window restarts with the new nonce
}

void test_wrong_code_limits_and_cooldown() {
    fresh_device(3);
    Pc pc = make_pc(0x30);
    uint8_t dev_pub[32], confirm[32];
    uint32_t code = 0;
    bool fresh = false;
    int64_t retry = 0;
    assert(!pair_begin(pc.cid, pc.pub, "PC", 0, dev_pub, &code, &fresh, &retry));
    assert(fresh && code < 1000000);
    assert(pair_pending(10));

    uint8_t bad[32] = {};
    int left = -1;
    assert(!std::strcmp(pair_finish(pc.cid, bad, 100, confirm, &left), "bad_code") && left == 2);
    assert(!std::strcmp(pair_finish(pc.cid, bad, 200, confirm, &left), "bad_code") && left == 1);
    assert(!std::strcmp(pair_finish(pc.cid, bad, 300, confirm, &left), "bad_code") && left == 0);
    assert(!pair_pending(301));
    assert(!std::strcmp(pair_finish(pc.cid, bad, 400, confirm, &left), "no_pairing"));

    assert(!std::strcmp(pair_begin(pc.cid, pc.pub, "PC", 1000, dev_pub, &code, &fresh, &retry),
                        "pair_cooldown"));
    assert(retry > 0 && retry <= kPairCooldownMs);
    assert(pair(pc, 300 + kPairCooldownMs));
    assert(paired_count() == 1);
}

void test_busy_retry_and_expiry() {
    fresh_device(5);
    Pc a = make_pc(0x40);
    Pc b = make_pc(0x50);
    uint8_t pub1[32], pub2[32], confirm[32];
    uint32_t code1 = 0, code2 = 0;
    bool fresh = false;
    int64_t retry = 0;
    assert(!pair_begin(a.cid, a.pub, "A pc!<>", 0, pub1, &code1, &fresh, &retry) && fresh);
    assert(std::string(pair_name()) == "A pc");  // sanitized for the device font
    // Lost-reply retry from the same PC: same code, no new popup.
    assert(!pair_begin(a.cid, a.pub, "A", 500, pub2, &code2, &fresh, &retry));
    assert(!fresh && code1 == code2 && std::memcmp(pub1, pub2, 32) == 0);
    // Another PC must wait.
    assert(!std::strcmp(pair_begin(b.cid, b.pub, "B", 600, pub2, &code2, &fresh, &retry), "pair_busy"));
    assert(retry > 0);
    uint8_t proof[32] = {};
    int left = -1;
    assert(!std::strcmp(pair_finish(b.cid, proof, 700, confirm, &left), "pair_busy"));
    // Expiry.
    assert(!pair_pending(kPairTtlMs));
    assert(!std::strcmp(pair_finish(a.cid, proof, kPairTtlMs + 1, confirm, &left), "no_pairing"));
    assert(pair(b, kPairTtlMs + 10));

    const uint8_t zero_pub[32] = {};
    assert(!std::strcmp(pair_begin(a.cid, zero_pub, "", kPairTtlMs * 3, pub2, &code2, &fresh, &retry),
                        "bad_pub"));
}

void test_slots_eviction_unpair_and_clear() {
    fresh_device(11);
    Pc pcs[4] = {make_pc(0x60), make_pc(0x70), make_pc(0x80), make_pc(0x90)};
    for (int i = 0; i < 3; ++i) assert(pair(pcs[i], i * 2000));
    assert(paired_count() == 3);
    assert(pair(pcs[3], 10000));  // evicts the oldest
    assert(paired_count() == 3);
    assert(!is_known(pcs[0].cid) && is_known(pcs[1].cid) && is_known(pcs[3].cid));
    assert(check(envelope(pcs[0], 1, "{}")) == Verdict::Unpaired);

    // Re-pairing an existing PC reuses its slot and replaces its key.
    uint8_t old_key[32];
    std::memcpy(old_key, pcs[1].key, 32);
    Pc stale = pcs[1];
    assert(pair(pcs[1], 20000));
    assert(paired_count() == 3);
    assert(std::memcmp(old_key, pcs[1].key, 32) != 0);
    assert(check(envelope(stale, 50, "{}")) == Verdict::BadMac);
    assert(check(envelope(pcs[1], 51, "{}")) == Verdict::Ok);

    Verified v{};
    auto pkt = envelope(pcs[3], 60, "{}");
    assert(verify(pkt.data(), pkt.size(), &v, nullptr) == Verdict::Ok);
    assert(unpair(v.slot));
    assert(!is_known(pcs[3].cid));
    assert(!unpair(v.slot));

    // Persisted across reboot.
    reset_for_test();
    assert(paired_count() == 2 && is_known(pcs[1].cid) && is_known(pcs[2].cid));

    assert(clear_all());
    assert(paired_count() == 0 && !mock_auth_has_store());
    reset_for_test();
    assert(paired_count() == 0);
}

void test_voice_lease() {
    fresh_device(17);
    Pc pc = make_pc(0x22);
    assert(pair(pc, 0));
    Verified v{};
    auto req = envelope(pc, 1, "{}");
    assert(verify(req.data(), req.size(), &v, nullptr) == Verdict::Ok);
    uint8_t challenge[16]{}, salt[16], renewed[16], key[32], tag[32];
    assert(voice_lease(v.slot, 23, 2000, challenge, salt));
    assert(!voice_lease(v.slot, 24, 2100, challenge, renewed));
    assert(voice_lease(v.slot, 23, 2200, challenge, renewed));
    assert(!std::memcmp(salt, renewed, 16));
    const CauthPart derivation[] = {{"PP-voice-v1",11},{boot_nonce(),8},{challenge,16},{salt,16}};
    assert(cauth_hmac_sha256(pc.key,32,derivation,4,key));
    uint8_t pkt[21] = {4};
    assert(voice_auth_seal(23, 2200, pkt, 1, sizeof(pkt)) == sizeof(pkt));
    assert(pkt[1] == 1);
    const CauthPart device[] = {{"D",1},{pkt,5}};
    assert(cauth_hmac_sha256(key,32,device,2,tag) && !std::memcmp(pkt+5,tag,16));
    assert(!voice_auth_open(23,2200,pkt,sizeof(pkt)));
    const CauthPart desktop[] = {{"P",1},{pkt,5}};
    assert(cauth_hmac_sha256(key,32,desktop,2,tag));
    std::memcpy(pkt+5,tag,16);
    assert(!voice_auth_open(24,2200,pkt,sizeof(pkt)));
    assert(voice_auth_open(23,2200,pkt,sizeof(pkt)) == 1);
    assert(!voice_auth_open(23,2201,pkt,sizeof(pkt)));
    assert(!voice_auth_seal(23, 14200, pkt, 1, sizeof(pkt)));
    assert(voice_lease(v.slot, 23, 14200, challenge, renewed));
    assert(std::memcmp(salt, renewed, 16));
    assert(!voice_auth_open(23,14201,pkt,sizeof(pkt)));
    assert(unpair(v.slot));
    assert(!voice_auth_seal(23,14202,pkt,1,sizeof(pkt)));
}

void test_save_failure_keeps_old_state() {
    fresh_device(13);
    Pc pc = make_pc(0xA0);
    assert(pair(pc, 0));
    Pc next = make_pc(0xB0);
    mock_auth_fail_save(true);
    uint8_t dev_pub[32], confirm[32], shared[32], proof[32], key[32], conf_pc[32];
    uint32_t code = 0;
    bool fresh = false;
    int64_t retry = 0;
    assert(!pair_begin(next.cid, next.pub, "", 5000, dev_pub, &code, &fresh, &retry));
    assert(cauth_x25519(next.priv, dev_pub, shared));
    assert(derive_pairing(shared, code_str(code).c_str(), next.cid, next.pub, dev_pub, proof, key, conf_pc));
    int left = -1;
    assert(!std::strcmp(pair_finish(next.cid, proof, 5100, confirm, &left), "save_failed"));
    assert(!is_known(next.cid) && is_known(pc.cid));
    mock_auth_fail_save(false);
    assert(paired_count() == 1);
}

}  // namespace

int main() {
    test_primitives_match_rfc();
    test_interop_vectors_match_python_client();
    test_pairing_and_envelope_checks();
    test_reboot_changes_nonce_and_keeps_pairing();
    test_wrong_code_limits_and_cooldown();
    test_busy_retry_and_expiry();
    test_slots_eviction_unpair_and_clear();
    test_voice_lease();
    test_save_failure_keeps_old_state();
    std::puts("test_companion_auth: PASS");
    return 0;
}
