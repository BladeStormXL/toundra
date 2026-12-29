#include "engine/programs/Signature.h"
#include <algorithm>
#include <cstring>
#include <span>
#include <vector>
#include <windows.h>
#include <bcrypt.h>

namespace Programs {

namespace {

/// 0 to 15, or -1.
int DigitOf(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool ParseDigits(std::string_view text, std::span<uint8_t> out) {
    if (text.size() != out.size() * 2) {
        return false;
    }

    for (size_t i = 0; i < out.size(); i++) {
        const int high = DigitOf(text[i * 2]);
        const int low = DigitOf(text[i * 2 + 1]);

        if (high < 0 || low < 0) {
            return false;
        }

        out[i] = static_cast<uint8_t>(high << 4 | low);
    }

    return true;
}

/** An algorithm of the system, closed with it. */
class Algorithm {
    public:
    explicit Algorithm(const wchar_t* name) {
        if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&this->m_handle, name, nullptr, 0))) {
            this->m_handle = nullptr;
        }
    }

    ~Algorithm() {
        if (this->m_handle) {
            BCryptCloseAlgorithmProvider(this->m_handle, 0);
        }
    }

    Algorithm(const Algorithm&) = delete;
    Algorithm& operator=(const Algorithm&) = delete;
    BCRYPT_ALG_HANDLE Get() const { return this->m_handle; }

    private:
    BCRYPT_ALG_HANDLE m_handle = nullptr;
};

/// The system takes what it only reads as if it wrote it.
uint8_t* Read(Casc::Bytes bytes) {
    return const_cast<uint8_t*>(bytes.data());
}

} // namespace

// ---- Digest

std::string Digest::Text() const {
    constexpr std::string_view DIGITS = "0123456789abcdef";
    std::string text;

    for (const uint8_t byte : this->bytes) {
        text += DIGITS[byte >> 4];
        text += DIGITS[byte & 15];
    }

    return text;
}

std::string Digest::Spaced() const {
    const std::string plain = this->Text();
    std::string text;

    for (size_t at = 0; at < plain.size(); at += 4) {
        text += at == 0 ? "" : at == plain.size() / 2 ? "\n" : " ";
        text += plain.substr(at, 4);
    }

    return text;
}

bool Digest::Parse(std::string_view text, Digest& digest) {
    return ParseDigits(text, digest.bytes);
}

bool Digest::ParseTyped(std::string_view text, Digest& digest) {
    std::string digits(text);
    std::erase_if(digits, [](char c) { return c == ' ' || c == '-' || c == ':'; });
    return Digest::Parse(digits, digest);
}

bool Digest::Of(Casc::Bytes bytes, Digest& digest) {
    Hasher hasher;
    hasher.Add(bytes);
    return hasher.Finish(digest);
}

// ---- Hasher

struct Hasher::State {
    Algorithm algorithm{ BCRYPT_SHA256_ALGORITHM };
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool isGood = false;
};

Hasher::Hasher() : m_state(std::make_unique<State>()) {
    this->m_state->isGood = this->m_state->algorithm.Get() && BCRYPT_SUCCESS(BCryptCreateHash(this->m_state->algorithm.Get(), &this->m_state->hash, nullptr, 0, nullptr, 0, 0));
}

Hasher::~Hasher() {
    if (this->m_state->hash) {
        BCryptDestroyHash(this->m_state->hash);
    }
}

void Hasher::Add(Casc::Bytes bytes) {
    while (this->m_state->isGood && !bytes.empty()) {
        const size_t count = std::min<size_t>(bytes.size(), 1u << 30);
        this->m_state->isGood = BCRYPT_SUCCESS(BCryptHashData(this->m_state->hash, Read(bytes), static_cast<ULONG>(count), 0));
        bytes = bytes.subspan(count);
    }
}

bool Hasher::Finish(Digest& digest) {
    const bool isDone = this->m_state->isGood && BCRYPT_SUCCESS(BCryptFinishHash(this->m_state->hash, digest.bytes.data(), static_cast<ULONG>(digest.bytes.size()), 0));
    this->m_state->isGood = false;
    return isDone;
}

// ---- Signature

bool Signature::Parse(std::string_view text, Signature& signature) {
    constexpr std::string_view FIRST = "toundra-signature 1\nkey ";
    constexpr std::string_view SECOND = "\nsignature ";
    constexpr size_t DIGITS = 128;

    if (text.size() != FIRST.size() + DIGITS + SECOND.size() + DIGITS + 1 || !text.starts_with(FIRST) || text.back() != '\n') {
        return false;
    }

    text.remove_prefix(FIRST.size());
    return ParseDigits(text.substr(0, DIGITS), signature.key) && text.substr(DIGITS).starts_with(SECOND) && ParseDigits(text.substr(DIGITS + SECOND.size(), DIGITS), signature.signature);
}

bool Signature::GetFingerprint(Digest& fingerprint) const {
    return Digest::Of(this->key, fingerprint);
}

bool Signature::Fits(Casc::Bytes signedBytes) const {
    Digest digest;
    const Algorithm algorithm(BCRYPT_ECDSA_P256_ALGORITHM);

    if (!algorithm.Get() || !Digest::Of(signedBytes, digest)) {
        return false;
    }

    const BCRYPT_ECCKEY_BLOB head = { BCRYPT_ECDSA_PUBLIC_P256_MAGIC, static_cast<ULONG>(this->key.size() / 2) };
    std::vector<uint8_t> blob(sizeof(head) + this->key.size());
    std::memcpy(blob.data(), &head, sizeof(head));
    std::ranges::copy(this->key, blob.begin() + sizeof(head));
    BCRYPT_KEY_HANDLE key = nullptr;

    // Without the flag BCRYPT_NO_KEY_VALIDATION the system refuses a point that is not on the curve.
    if (!BCRYPT_SUCCESS(BCryptImportKeyPair(algorithm.Get(), nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(), static_cast<ULONG>(blob.size()), 0))) {
        return false;
    }

    const NTSTATUS result = BCryptVerifySignature(key, nullptr, digest.bytes.data(), static_cast<ULONG>(digest.bytes.size()), Read(this->signature), static_cast<ULONG>(this->signature.size()), 0);
    BCryptDestroyKey(key);
    return result == 0;
}

} // namespace Programs
