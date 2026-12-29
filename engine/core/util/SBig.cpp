#include "engine/core/util/SBig.h"
#include <cstdint>
#include <cstring>
#include <malloc.h>
#include <vector>
#include "engine/base/HookPoint.h"
#include "engine/storm/storm.h"

inline uint32_t ExtractLowPart(uint64_t& value) {
    uint32_t low = static_cast<uint32_t>(value);
    value >>= 32;
    return low;
}

inline uint32_t ExtractLowPartSx(uint64_t& value) {
    uint32_t low = static_cast<uint32_t>(value);
    value >>= 32;

    if (value >= 0x80000000) {
        value |= 0xFFFFFFFF00000000ULL;
    }

    return low;
}

inline uint32_t ExtractLowPartLargeSum(uint64_t& value, uint64_t add) {
    value += add;
    uint32_t carry = value < add;
    uint32_t low = ExtractLowPart(value);
    value += static_cast<uint64_t>(carry) << 32;
    return low;
}

inline void InsertLowPart(uint64_t& value, uint32_t low) {
    value = (value << 32) + low;
}

inline uint64_t MakeLarge(uint32_t low, uint32_t high) {
    return low + (static_cast<uint64_t>(high) << 32);
}

Toundra::BigBuffer::BigBuffer() {
    this->m_offset = 0;
}

uint32_t& Toundra::BigBuffer::operator[](uint32_t index) {
    this->GrowToFit(index);
    return this->m_data[index + this->m_offset];
}

uint32_t Toundra::BigBuffer::operator[](uint32_t index) const {
    return this->IsUsed(index) ? this->m_data[index + this->m_offset] : 0;
}

inline void Toundra::BigBuffer::Clear() {
    this->m_data.resize(this->m_offset, 0);
}

uint32_t Toundra::BigBuffer::Count() const {
    return static_cast<uint32_t>(this->m_data.size()) - this->m_offset;
}

inline void Toundra::BigBuffer::GrowToFit(uint32_t index) {
    uint32_t count = index + this->m_offset + 1;
    uint32_t size = static_cast<uint32_t>(this->m_data.size());
    this->m_data.resize(count < size ? size : count, 0);
}

inline int32_t Toundra::BigBuffer::IsUsed(uint32_t index) const {
    return index + this->m_offset < this->m_data.size();
}

inline void Toundra::BigBuffer::SetCount(uint32_t count) {
    this->m_data.resize(count + this->m_offset, 0);
}

inline void Toundra::BigBuffer::SetOffset(uint32_t offset) {
    this->m_offset = offset;

    if (offset) {
        this->GrowToFit(0xFFFFFFFF);
    }
}

void Toundra::BigBuffer::Trim() const {
    while (this->Count() && !this->m_data.back()) {
        this->m_data.pop_back();
    }
}

inline Toundra::BigStack::BigStack() {
    this->m_used = 0;
}

inline Toundra::BigStack::~BigStack() = default;

inline Toundra::BigBuffer& Toundra::BigStack::Alloc(uint32_t* count) {
    if (count) {
        ++*count;
    }

    return this->m_buffer[this->m_used++];
}

inline void Toundra::BigStack::Free(uint32_t count) {
    this->m_used -= count;
}

inline Toundra::BigBuffer& Toundra::BigStack::MakeDistinct(BigBuffer& orig, int32_t required) {
    return required ? this->Alloc(nullptr) : orig;
}

inline void Toundra::BigStack::UnmakeDistinct(BigBuffer& orig, BigBuffer& distinct) {
    if (&orig != &distinct) {
        orig = distinct;
        this->Free(1);
    }
}

inline std::vector<uint8_t>& Toundra::BigData::Output() const {
    return this->m_output;
}

inline Toundra::BigBuffer& Toundra::BigData::Primary() {
    return this->m_primary;
}

inline const Toundra::BigBuffer& Toundra::BigData::Primary() const {
    return this->m_primary;
}

inline Toundra::BigStack& Toundra::BigData::Stack() const {
    return this->m_stack;
}

static int32_t Compare(const Toundra::BigBuffer& a, const Toundra::BigBuffer& b) {
    int32_t result = 0;

    for (uint32_t i = 0; a.IsUsed(i) || b.IsUsed(i); ++i) {
        if (a[i] != b[i]) {
            result = b[i] < a[i] ? 1 : -1;
        }
    }

    return result;
}

static uint32_t HighBitPos(const Toundra::BigBuffer& a) {
    uint32_t index = a.Count();

    while (index) {
        --index;

        if (a[index]) {
            uint32_t mask = 0x80000000;

            for (uint32_t bit = 32; bit; mask >>= 1) {
                --bit;

                if (a[index] & mask) {
                    return bit + 32 * index;
                }
            }
        }
    }

    return 0;
}

static void Div(Toundra::BigBuffer& a, uint32_t* b, const Toundra::BigBuffer& c, uint64_t d) {
    a.SetCount(c.Count());

    uint64_t data = 0;
    uint32_t i = c.Count();

    while (i) {
        --i;
        InsertLowPart(data, c[i]);
        a[i] = static_cast<uint32_t>(data / d);
        data %= d;
    }

    a.Trim();
    *b = static_cast<uint32_t>(data);
}

static void Mul(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, uint64_t c) {
    uint64_t carry = 0;
    uint32_t i = 0;

    for (; carry || b.IsUsed(i); ++i) {
        carry += b[i] * c;
        a[i] = ExtractLowPart(carry);
    }

    a.SetCount(i);
}

static void Mul(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, const Toundra::BigBuffer& c, Toundra::BigStack& stack) {
    Toundra::BigBuffer& aa = stack.MakeDistinct(a, &a == &b || &a == &c);
    aa.Clear();

    for (uint32_t bIndex = 0; b.IsUsed(bIndex); ++bIndex) {
        uint64_t carry = 0;
        uint32_t cIndex = 0;

        for (; c.IsUsed(cIndex); ++cIndex) {
            carry += aa[bIndex + cIndex] + static_cast<uint64_t>(b[bIndex]) * c[cIndex];
            aa[bIndex + cIndex] = ExtractLowPart(carry);
        }

        aa[bIndex + cIndex] = ExtractLowPart(carry);
    }

    stack.UnmakeDistinct(a, aa);
}

static void Shl(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, uint32_t c) {
    uint32_t cWords = c >> 5;
    uint32_t cBits = c & 0x1F;
    uint32_t aCount = b.Count() + cWords + 1;
    uint32_t aIndex = aCount;

    while (aIndex) {
        --aIndex;
        uint32_t value = 0;

        if (aIndex >= cWords) {
            value = b[aIndex - cWords] << cBits;

            if (aIndex > cWords) {
                if (cBits) {
                    value += b[aIndex - cWords - 1] >> (32 - cBits);
                }
            }
        }

        a[aIndex] = value;
    }

    a.SetCount(aCount);
    a.Trim();
}

static void Shr(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, uint32_t c) {
    uint32_t cWords = c >> 5;
    uint32_t cBits = c & 0x1F;
    uint32_t i = 0;

    for (; b.IsUsed(i + cWords); ++i) {
        uint32_t value = b[i + cWords] >> cBits;

        if (cBits) {
            value += b[i + cWords + 1] << (32 - cBits);
        }

        a[i] = value;
    }

    a.SetCount(i);
}

static void Square(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, Toundra::BigStack& stack) {
    Toundra::BigBuffer& aa = stack.MakeDistinct(a, &a == &b);
    aa.Clear();

    for (uint32_t i = 0; b.IsUsed(i); ++i) {
        uint64_t carry = 0;
        uint32_t j = 0;

        for (; j <= i; ++j) {
            uint64_t mul = static_cast<uint64_t>(b[i]) * b[j];
            uint64_t add = mul + aa[i + j];

            if (j < i) {
                carry += mul;
            }

            aa[i + j] = ExtractLowPartLargeSum(carry, add);
        }

        aa[i + j] = ExtractLowPart(carry);
    }

    stack.UnmakeDistinct(a, aa);
}

static void Sub(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, const Toundra::BigBuffer& c) {
    uint64_t borrow = 0;
    uint32_t i = 0;

    for (; b.IsUsed(i) || c.IsUsed(i); ++i) {
        borrow += b[i] - static_cast<uint64_t>(c[i]);
        a[i] = ExtractLowPartSx(borrow);
    }

    a.SetCount(i);
    STORM_ASSERT(!borrow);
}

inline void SetZero(Toundra::BigBuffer& a) {
    a.Clear();
}

inline void SetOne(Toundra::BigBuffer& a) {
    a.SetCount(1);
    a[0] = 1;
}

static void FromBinary(Toundra::BigBuffer& a, const void* data, uint32_t bytes) {
    a.Clear();

    for (uint32_t i = 0; i < bytes; ++i) {
        uint32_t byte = static_cast<const uint8_t*>(data)[i];
        a[i >> 2] = ((i & 3) ? a[i >> 2] : 0) + (byte << (8 * (i & 3)));
    }
}

static void ToBinaryAppend(std::vector<uint8_t>& output, const Toundra::BigBuffer& a) {
    for (uint32_t i = 0; i < 4 * a.Count(); ++i) {
        uint32_t value = a[i >> 2] >> (8 * (i & 3));

        if (value || (i >> 2) + 1 < a.Count()) {
            output.push_back(static_cast<uint8_t>(value));
        }
    }
}

inline void ToBinary(std::vector<uint8_t>& output, const Toundra::BigBuffer& a) {
    output.clear();
    ToBinaryAppend(output, a);
}

static void Div(Toundra::BigBuffer& a, Toundra::BigBuffer& b, const Toundra::BigBuffer& c, const Toundra::BigBuffer& d, Toundra::BigStack& stack) {
    c.Trim();
    d.Trim();

    uint32_t cCount = c.Count();
    uint32_t dCount = d.Count();

    if (dCount > cCount) {
        b = c;
        SetZero(a);
        return;
    }

    if (dCount <= 1) {
        Div(a, &b[0], c, d[0]);
        b.SetCount(1);
        return;
    }

    uint32_t allocCount = 0;
    Toundra::BigBuffer& cc = stack.Alloc(&allocCount);
    Toundra::BigBuffer& dd = stack.Alloc(&allocCount);
    Toundra::BigBuffer& work = stack.Alloc(&allocCount);

    uint32_t shift = 31 - (HighBitPos(d) & 0x1F);
    Shl(cc, c, shift);
    Shl(dd, d, shift);

    uint32_t t = dd[dCount - 1] + 1;
    uint32_t index = cCount - dCount + 1;
    a.SetCount(index);

    while (index) {
        --index;
        a.SetOffset(index);
        cc.SetOffset(index);

        if (t) {
            a[0] = static_cast<uint32_t>(MakeLarge(cc[dCount - 1], cc[dCount]) / t);
        } else {
            a[0] = cc[dCount];
        }

        if (a[0]) {
            Mul(work, dd, a[0]);
            Sub(cc, cc, work);
        }

        while (cc[dCount] || Compare(cc, dd) >= 0) {
            ++a[0];
            Sub(cc, cc, dd);
        }
    }

    Shr(b, cc, shift);
    b.Trim();
    stack.Free(allocCount);
}

inline void MulMod(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, const Toundra::BigBuffer& c, const Toundra::BigBuffer& d, Toundra::BigStack& stack) {
    uint32_t allocCount = 0;
    Toundra::BigBuffer& temp = stack.Alloc(&allocCount);
    Mul(temp, b, c, stack);
    Div(temp, a, temp, d, stack);
    stack.Free(allocCount);
}

static void PowMod(Toundra::BigBuffer& a, const Toundra::BigBuffer& b, const Toundra::BigBuffer& c, const Toundra::BigBuffer& d, Toundra::BigStack& stack) {
    c.Trim();

    if (!c.Count()) {
        SetOne(a);
        return;
    }

    uint32_t allocCount = 0;
    Toundra::BigBuffer& temp = stack.Alloc(&allocCount);
    Toundra::BigBuffer& b2 = stack.Alloc(&allocCount);
    Toundra::BigBuffer& b3 = stack.Alloc(&allocCount);
    Toundra::BigBuffer& aa = stack.MakeDistinct(a, &a == &b || &a == &c || &a == &d);

    MulMod(b2, b, b, d, stack);
    MulMod(b3, b2, b, d, stack);

    const Toundra::BigBuffer* bPower[3] = { &b, &b2, &b3 };
    SetOne(aa);

    uint32_t cIndex = c.Count();

    while (cIndex) {
        --cIndex;
        uint32_t ci = c[cIndex];
        uint32_t ciBits = 32;

        if (cIndex + 1 == c.Count()) {
            while (!(ci & 0xC0000000)) {
                ci <<= 2;
                ciBits -= 2;
            }
        }

        for (uint32_t bit = 0; bit < ciBits; bit += 2) {
            Square(aa, aa, stack);
            Div(temp, aa, aa, d, stack);
            Square(aa, aa, stack);
            Div(temp, aa, aa, d, stack);

            if (ci >> 30) {
                MulMod(aa, aa, *bPower[(ci >> 30) - 1], d, stack);
            }

            ci <<= 2;
        }
    }

    stack.UnmakeDistinct(a, aa);
    stack.Free(allocCount);
}

inline void Toundra::SBigDel(BigData* num) {
    delete num;
}

inline void Toundra::SBigFromBinary(BigData* num, const void* data, uint32_t bytes) {
    FromBinary(num->Primary(), data, bytes);
}

void Toundra::SBigNew(BigData** num) {
    *num = new BigData;
}

inline void Toundra::SBigPowMod(BigData* a, const BigData* b, const BigData* c, const BigData* d) {
    PowMod(a->Primary(), b->Primary(), c->Primary(), d->Primary(), a->Stack());
}

void Toundra::SBigToBinaryBuffer(const BigData* num, void* data, uint32_t maxBytes, uint32_t* bytes) {
    std::vector<uint8_t>& output = num->Output();
    ToBinary(output, num->Primary());

    uint32_t count = maxBytes;

    if (output.size() < maxBytes) {
        count = static_cast<uint32_t>(output.size());
    }

    memcpy(data, output.data(), count);

    if (bytes) {
        *bytes = count;
    }
}

inline Toundra::BigNum::BigNum() {
    SBigNew(&this->m_data);
}

inline Toundra::BigNum::~BigNum() {
    SBigDel(this->m_data);
}

inline void Toundra::BigNum::FromBinary(const void* data, uint32_t bytes) {
    SBigFromBinary(this->m_data, data, bytes);
}

inline Toundra::BigNum& Toundra::BigNum::PowMod(const BigNum& b, const BigNum& c, const BigNum& d) {
    SBigPowMod(this->m_data, b.m_data, c.m_data, d.m_data);
    return *this;
}

inline void* Toundra::BigNum::ToBinaryBuffer(void* data, uint32_t bytes) const {
    uint32_t written;
    SBigToBinaryBuffer(this->m_data, data, bytes, &written);

    if (written < bytes) {
        memset(static_cast<uint8_t*>(data) + written, 0, bytes - written);
    }

    return data;
}

inline void Toundra::Crypt::RSA::Prepare(const void* modulus, uint32_t mLength, const void* exponent, uint32_t eLength) {
    this->m_modulus.FromBinary(modulus, mLength);
    this->m_exponent.FromBinary(exponent, eLength);
}

void Toundra::Crypt::RSA::Process(uint8_t* data, uint32_t length) {
    BigNum src;
    src.FromBinary(data, length);
    BigNum dst;
    dst.PowMod(src, this->m_exponent, this->m_modulus);
    dst.ToBinaryBuffer(data, length);
}

void Toundra::SSignatureVerifyStream_Begin(SSignatureData** token, uint32_t modulusSize, uint32_t pubExponentSize) {
    *token = new SSignatureData;
    (*token)->modulusSize = modulusSize;
    (*token)->pubExponentSize = pubExponentSize;
    (*token)->magicBufferUsed = 0;
    (*token)->magicBufferSize = modulusSize + 4;
    (*token)->magicBuffer.SetCount((*token)->magicBufferSize);
    memset((*token)->magicBuffer.m_data, 0, (*token)->magicBufferSize);
    (*token)->sha.Prepare();
}

void Toundra::SSignatureVerifyStream_ProvideData(SSignatureData* token, const uint8_t* data, uint32_t size) {
    int32_t excess = size - token->magicBufferSize;

    if (excess >= 0) {
        if (token->magicBufferUsed) {
            token->sha.Process(token->magicBuffer.m_data, token->magicBufferUsed);
        }

        if (excess > 0) {
            token->sha.Process(data, excess);
        }

        memcpy(token->magicBuffer.m_data, data + excess, token->magicBufferSize);
        token->magicBufferUsed = token->magicBufferSize;
    } else {
        int32_t flush = size + token->magicBufferUsed - token->magicBufferSize;

        if (flush > 0) {
            token->sha.Process(token->magicBuffer.m_data, flush);
            token->magicBufferUsed -= flush;
            memmove(token->magicBuffer.m_data, token->magicBuffer.m_data + flush, token->magicBufferUsed);
        }

        memcpy(token->magicBuffer.m_data + token->magicBufferUsed, data, size);
        token->magicBufferUsed += size;
    }
}

HOOK_KEPT // whether a signature is good
bool Toundra::SSignatureVerifyStream_Finish(SSignatureData* token, const uint8_t* modulus, const uint8_t* pubExponent) {
    bool result = false;

    if (token->magicBufferUsed == token->magicBufferSize && *reinterpret_cast<uint32_t*>(token->magicBuffer.m_data) == 'SIGN') {
        uint8_t* generated = static_cast<uint8_t*>(alloca(token->modulusSize));
        memset(generated, 0xBB, token->modulusSize);
        generated[token->modulusSize - 1] = 0x0B;
        token->sha.Finish(*reinterpret_cast<SHA1::Digest*>(generated));

        uint8_t* stored = static_cast<uint8_t*>(alloca(token->modulusSize));
        memcpy(stored, token->magicBuffer.m_data + 4, token->modulusSize);

        Crypt::RSA decoder;
        decoder.Prepare(modulus, token->modulusSize, pubExponent, token->pubExponentSize);
        decoder.Process(stored, token->modulusSize);
        result = memcmp(stored, generated, token->modulusSize) == 0;
    }

    if (token->magicBuffer.m_data) {
        delete[] token->magicBuffer.m_data;
    }

    delete token;

    return result;
}
