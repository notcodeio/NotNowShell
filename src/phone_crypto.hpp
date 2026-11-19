#pragma once
// Phone link, the cryptography: only what Windows ships (CNG, bcrypt.dll). P-256 key agreement (ECDH), HMAC-SHA256, AES-256-GCM.
// The Android side uses the Java equivalents with the same byte layouts (docs/PHONE.md).
#include <windows.h>
#include <bcrypt.h>
#include <string>
#include <vector>
#include "phone_proto.hpp"

namespace phone::crypto {
inline std::string random(size_t size) {
    std::string out(size, '\0');
    BCryptGenRandom(nullptr, (PUCHAR)out.data(), (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return out;
}
inline std::string hmac(const std::string& key, const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    std::string out(32, '\0');
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) return {};
    NTSTATUS status = BCryptHash(alg, (PUCHAR)key.data(), (ULONG)key.size(), (PUCHAR)data.data(), (ULONG)data.size(), (PUCHAR)out.data(), 32);
    BCryptCloseAlgorithmProvider(alg, 0);
    return status == 0 ? out : std::string();
}
inline std::string sha256(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    std::string out(32, '\0');
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    NTSTATUS status = BCryptHash(alg, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), (PUCHAR)out.data(), 32);
    BCryptCloseAlgorithmProvider(alg, 0);
    return status == 0 ? out : std::string();
}
// One ephemeral P-256 key pair: publicKey() is the 65 bytes that go on the wire; agree() gives the 32 byte shared secret.
class KeyPair {
public:
    KeyPair() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0) != 0) return;
        if (BCryptGenerateKeyPair(alg_, &key_, 256, 0) != 0 || BCryptFinalizeKeyPair(key_, 0) != 0) key_ = nullptr;
    }
    ~KeyPair() {
        if (key_) BCryptDestroyKey(key_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    KeyPair(const KeyPair&) = delete;
    KeyPair& operator=(const KeyPair&) = delete;
    bool ok() const { return key_ != nullptr; }
    std::string publicKey() const {
        ULONG size = 0;
        if (!key_ || BCryptExportKey(key_, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &size, 0) != 0) return {};
        std::string blob(size, '\0');
        if (BCryptExportKey(key_, nullptr, BCRYPT_ECCPUBLIC_BLOB, (PUCHAR)blob.data(), size, &size, 0) != 0 || size != sizeof(BCRYPT_ECCKEY_BLOB) + 64) return {};
        return std::string("\x04", 1) + blob.substr(sizeof(BCRYPT_ECCKEY_BLOB), 64); // header, then X (32) and Y (32), big endian
    }
    std::string agree(const std::string& peerPublic) const {
        if (!key_ || peerPublic.size() != PublicKeySize || peerPublic[0] != 4) return {};
        BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDH_PUBLIC_P256_MAGIC, 32};
        std::string blob((const char*)&header, sizeof header);
        blob += peerPublic.substr(1);
        BCRYPT_KEY_HANDLE peer = nullptr;
        if (BCryptImportKeyPair(alg_, nullptr, BCRYPT_ECCPUBLIC_BLOB, &peer, (PUCHAR)blob.data(), (ULONG)blob.size(), 0) != 0) return {}; // also refuses a point that is not on the curve
        BCRYPT_SECRET_HANDLE secret = nullptr;
        std::string out;
        if (BCryptSecretAgreement(key_, peer, &secret, 0) == 0) {
            ULONG size = 0;
            std::string raw(32, '\0');
            if (BCryptDeriveKey(secret, BCRYPT_KDF_RAW_SECRET, nullptr, (PUCHAR)raw.data(), 32, &size, 0) == 0 && size == 32)
                out.assign(raw.rbegin(), raw.rend()); // CNG hands the raw X coordinate little endian; Java gives it big endian
            BCryptDestroySecret(secret);
        }
        BCryptDestroyKey(peer);
        return out;
    }
private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
};
// AES-256-GCM with a 12 byte nonce made of the message counter (4 zero bytes + u64 big endian): one key per direction, a counter never repeats.
class Aead {
public:
    bool setKey(const std::string& key) {
        close();
        if (key.size() != 32 || BCryptOpenAlgorithmProvider(&alg_, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return false;
        BCryptSetProperty(alg_, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
        return BCryptGenerateSymmetricKey(alg_, &key_, nullptr, 0, (PUCHAR)key.data(), 32, 0) == 0;
    }
    ~Aead() { close(); }
    Aead() = default;
    Aead(const Aead&) = delete;
    Aead& operator=(const Aead&) = delete;
    std::string seal(uint64_t counter, const std::string& plain) const {
        if (!key_) return {};
        auto nonce = nonceOf(counter);
        std::string tag(16, '\0'), cipher(plain.size(), '\0');
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce.data();
        info.cbNonce = 12;
        info.pbTag = (PUCHAR)tag.data();
        info.cbTag = 16;
        ULONG done = 0;
        if (BCryptEncrypt(key_, (PUCHAR)plain.data(), (ULONG)plain.size(), &info, nullptr, 0, (PUCHAR)cipher.data(), (ULONG)cipher.size(), &done, 0) != 0) return {};
        Writer w;
        w.u64(counter);
        w.out += cipher;
        w.out += tag;
        return w.out;
    }
    // `sealed` is counter + cipher + tag; the counter goes to `counter` so the caller can refuse a repeat.
    bool open(const std::string& sealed, uint64_t& counter, std::string& plain) const {
        if (!key_ || sealed.size() < 8 + 16) return false;
        Reader r(sealed);
        counter = r.u64();
        std::string cipher = sealed.substr(8, sealed.size() - 8 - 16), tag = sealed.substr(sealed.size() - 16);
        auto nonce = nonceOf(counter);
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce.data();
        info.cbNonce = 12;
        info.pbTag = (PUCHAR)tag.data();
        info.cbTag = 16;
        plain.assign(cipher.size(), '\0');
        ULONG done = 0;
        return BCryptDecrypt(key_, (PUCHAR)cipher.data(), (ULONG)cipher.size(), &info, nullptr, 0, (PUCHAR)plain.data(), (ULONG)plain.size(), &done, 0) == 0;
    }
private:
    static std::string nonceOf(uint64_t counter) {
        Writer w;
        w.u32(0).u64(counter);
        return w.out;
    }
    void close() {
        if (key_) BCryptDestroyKey(key_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
        key_ = nullptr;
        alg_ = nullptr;
    }
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
};
// The key schedule (the Android side repeats it):
//   transcript = SHA256(helloFrame || welcomeFrame)
//   ikm        = HMAC(storedSecret or 32 zero bytes while pairing, shared || transcript)
//   c2s key    = HMAC(ikm, "notnow c2s"),  s2c key = HMAC(ikm, "notnow s2c")
//   stored secret (kept by both after the user confirmed the number) = HMAC(ikm, "notnow secret")
struct Keys {
    std::string transcript, clientToServer, serverToClient, secret;
};
inline Keys schedule(const std::string& shared, const std::string& helloFrame, const std::string& welcomeFrame, const std::string& storedSecret) {
    Keys k;
    k.transcript = sha256(helloFrame + welcomeFrame);
    std::string ikm = hmac(storedSecret.empty() ? std::string(32, '\0') : storedSecret, shared + k.transcript);
    k.clientToServer = hmac(ikm, "notnow c2s");
    k.serverToClient = hmac(ikm, "notnow s2c");
    k.secret = hmac(ikm, "notnow secret");
    return k;
}
} // namespace phone::crypto
