#include "Pdb.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <unordered_set>
#include "game/extensions/HookListFormat.h"

namespace {
    // A reader that never leaves its bytes: past the end it gives zeros.
    struct Reader {
        std::span<const uint8_t> data;
        size_t at = 0;

        template <class T> T Get() {
            T value{};

            if (this->at + sizeof(T) <= this->data.size()) {
                memcpy(&value, this->data.data() + this->at, sizeof(T));
            }

            this->at += sizeof(T);
            return value;
        }

        std::string Text() {
            std::string text;

            while (this->at < this->data.size() && this->data[this->at]) {
                text += static_cast<char>(this->data[this->at++]);
            }

            this->at++;
            return text;
        }

        // A number of a type record: itself, or the kind of what follows.
        uint64_t Number() {
            const uint16_t first = this->Get<uint16_t>();

            switch (first) {
                case 0x8000: return static_cast<uint64_t>(this->Get<int8_t>());
                case 0x8001: return static_cast<uint64_t>(this->Get<int16_t>());
                case 0x8002: return this->Get<uint16_t>();
                case 0x8003: return static_cast<uint64_t>(this->Get<int32_t>());
                case 0x8004: return this->Get<uint32_t>();
                case 0x8009: return static_cast<uint64_t>(this->Get<int64_t>());
                case 0x800A: return this->Get<uint64_t>();
                default: return first;
            }
        }

        bool Done() const {
            return this->at >= this->data.size();
        }

        void Skip(size_t bytes) {
            this->at += bytes;
        }

        void Align() {
            this->at = (this->at + 3) & ~size_t{ 3 };
        }
    };

    enum : uint16_t {
        MODIFIER = 0x1001, POINTER = 0x1002, PROCEDURE = 0x1008, MFUNCTION = 0x1009, ARGLIST = 0x1201, FIELDLIST = 0x1203, BITFIELD = 0x1205, METHODLIST = 0x1206,
        BCLASS = 0x1400, VBCLASS = 0x1401, IVBCLASS = 0x1402, INDEX = 0x1404, VFUNCTAB = 0x1409, ENUMERATE = 0x1502, ARRAY = 0x1503,
        CLASS = 0x1504, STRUCTURE = 0x1505, UNION = 0x1506, ENUM = 0x1507, MEMBER = 0x150D, STMEMBER = 0x150E, METHOD = 0x150F,
        NESTTYPE = 0x1510, ONEMETHOD = 0x1511, FUNC_ID = 0x1601, MFUNC_ID = 0x1602, STRING_ID = 0x1605,
    };

    enum : uint16_t { S_LPROC32 = 0x110F, S_GPROC32 = 0x1110, S_LPROC32_ID = 0x1146, S_GPROC32_ID = 0x1147, S_INLINESITE = 0x114D, S_END = 0x0006, S_BLOCK32 = 0x1103, S_LOCAL = 0x113E };

    struct Basic {
        uint32_t kind;
        const char* name;
        uint32_t size;
    };

    const Basic BASICS[] = {
        { 0x03, "void", 0 }, { 0x10, "signed char", 1 }, { 0x20, "unsigned char", 1 }, { 0x30, "bool", 1 }, { 0x70, "char", 1 },
        { 0x71, "wchar_t", 2 }, { 0x7A, "char16_t", 2 }, { 0x7B, "char32_t", 4 }, { 0x7C, "char8_t", 1 }, { 0x68, "signed char", 1 },
        { 0x69, "unsigned char", 1 }, { 0x11, "short", 2 }, { 0x21, "unsigned short", 2 }, { 0x72, "short", 2 }, { 0x73, "unsigned short", 2 },
        { 0x12, "long", 4 }, { 0x22, "unsigned long", 4 }, { 0x74, "int", 4 }, { 0x75, "unsigned int", 4 }, { 0x13, "long long", 8 },
        { 0x23, "unsigned long long", 8 }, { 0x76, "long long", 8 }, { 0x77, "unsigned long long", 8 }, { 0x40, "float", 4 },
        { 0x41, "double", 8 }, { 0x42, "long double", 16 }, { 0x08, "long", 4 },
    };

    const Basic* BasicOf(uint32_t type) {
        for (const Basic& basic : BASICS) {
            if (basic.kind == (type & 0xFF)) {
                return &basic;
            }
        }

        return nullptr;
    }

    constexpr uint32_t FIRST = 0x1000;
    constexpr size_t LONGEST_FIELDS = 80; // in a signature: longer than this they are a number

    // The classes of the standard library that name their copy, as far as we know them. These are nothing but what they hold.
    constexpr const char* HOLDING[] = { "span<", "basic_string_view<", "optional<", "__optional_", "pair<", "tuple<", "__tuple_", "variant<", "__variant_detail::" };
    // These have a copy or an end that is code of its own, whatever they hold.
    constexpr const char* OWNING[] = { "unique_ptr<", "shared_ptr<", "weak_ptr<", "basic_string<", "vector<", "deque<", "list<", "forward_list<", "map<", "multimap<", "set<", "multiset<", "unordered_map<",
        "unordered_multimap<", "unordered_set<", "unordered_multiset<", "function<", "thread", "jthread", "lock_guard<", "unique_lock<", "path" };

    // Where the name of a class begins after its scope, which may be a class with arguments of its own.
    size_t OwnNameAt(const std::string& name) {
        size_t start = 0;

        for (size_t i = 0, depth = 0; i < name.size(); i++) {
            depth += name[i] == '<' ? 1 : name[i] == '>' && depth ? -1 : 0;

            if (!depth && !name.compare(i, 2, "::")) {
                start = i + 2;
            }
        }

        return start;
    }
}

const Pdb::Record* Pdb::Type(uint32_t index) const {
    return index >= FIRST && index - FIRST < this->m_types.size() ? &this->m_types[index - FIRST] : nullptr;
}

const Pdb::Record* Pdb::Id(uint32_t index) const {
    return index >= FIRST && index - FIRST < this->m_ids.size() ? &this->m_ids[index - FIRST] : nullptr;
}

static bool IsClass(uint16_t kind) {
    return kind == CLASS || kind == STRUCTURE || kind == UNION;
}

// The head of a class, a union or an enum.
struct Head {
    uint16_t properties;
    uint32_t fields;
    uint32_t underlying;
    uint64_t size;
    std::string name;
};

static Head HeadOf(uint16_t kind, std::span<const uint8_t> data) {
    Reader in{ data };
    Head head{};
    in.Skip(2);
    head.properties = in.Get<uint16_t>();

    if (kind == ENUM) {
        head.underlying = in.Get<uint32_t>();
        head.fields = in.Get<uint32_t>();
    } else {
        head.fields = in.Get<uint32_t>();

        if (kind != UNION) {
            in.Skip(8);
        }

        head.size = in.Number();
    }

    head.name = in.Text();
    return head;
}

// A class is often only declared where it is used: the same name, whole.
uint32_t Pdb::Whole(uint32_t index) const {
    const Record* record = this->Type(index);

    if (record && (IsClass(record->kind) || record->kind == ENUM)) {
        const Head head = HeadOf(record->kind, record->data);

        if (head.properties & 0x80) {
            auto found = this->m_whole.find(head.name);
            return found == this->m_whole.end() ? index : found->second;
        }
    }

    return index;
}

uint32_t Pdb::WithoutConst(uint32_t type, bool& isConst) const {
    for (const Record* record = this->Type(type); record && record->kind == MODIFIER; record = this->Type(type)) {
        Reader in{ record->data };
        type = in.Get<uint32_t>();
        isConst |= (in.Get<uint16_t>() & 1) != 0;
    }

    return type;
}

uint32_t Pdb::Pointed(uint32_t type, int& kind, bool& isConst) const {
    bool ignored = false;
    type = this->WithoutConst(type, ignored);
    kind = 0;
    isConst = false;

    if (type < FIRST) {
        if (type & 0xF00) {
            kind = 1;
            return type & 0xFF;
        }

        return type;
    }

    const Record* record = this->Type(type);

    if (!record || record->kind != POINTER) {
        return type;
    }

    Reader in{ record->data };
    const uint32_t to = in.Get<uint32_t>();
    const uint32_t mode = in.Get<uint32_t>() >> 5 & 7;
    kind = mode == 0 ? 1 : mode == 1 || mode == 4 ? 2 : 0;
    return kind ? this->WithoutConst(to, isConst) : type;
}

bool Pdb::ArrayOf(uint32_t type, uint32_t& element, uint64_t& count) const {
    const Record* record = this->Type(type);

    if (!record || record->kind != ARRAY) {
        return false;
    }

    Reader in{ record->data };
    element = in.Get<uint32_t>();
    in.Skip(4);
    const uint64_t whole = in.Number();
    const uint64_t one = this->TypeSize(element);
    count = one ? whole / one : 0;
    return true;
}

bool Pdb::EnumOf(uint32_t type, uint32_t& underlying) const {
    const Record* record = this->Type(type);

    if (!record || record->kind != ENUM) {
        return false;
    }

    // Where it is only declared its size is given too; another enum may have the same name.
    underlying = HeadOf(ENUM, record->data).underlying;

    if (!underlying) {
        underlying = HeadOf(ENUM, this->Type(this->Whole(type))->data).underlying;
    }

    return true;
}

std::string Pdb::TypeName(uint32_t type) const {
    if (type < FIRST) {
        if (type == 0x103) {
            return "std::nullptr_t";
        }

        const Basic* basic = BasicOf(type);
        return (basic ? std::string(basic->name) : "?" + std::to_string(type)) + (type & 0xF00 ? "*" : "");
    }

    const Record* record = this->Type(type);

    if (!record) {
        return "?";
    }

    Reader in{ record->data };

    switch (record->kind) {
        case MODIFIER: {
            const uint32_t of = in.Get<uint32_t>();
            const uint16_t how = in.Get<uint16_t>();
            return std::string(how & 1 ? "const " : "") + (how & 2 ? "volatile " : "") + this->TypeName(of);
        }
        case POINTER: {
            const uint32_t to = in.Get<uint32_t>();
            const uint32_t how = in.Get<uint32_t>();
            const uint32_t mode = how >> 5 & 7;

            if (mode == 2 || mode == 3) {
                return this->TypeName(to) + " " + this->TypeName(in.Get<uint32_t>()) + "::*";
            }

            return this->TypeName(to) + (mode == 1 ? "&" : mode == 4 ? "&&" : "*");
        }
        case PROCEDURE:
        case MFUNCTION:
            return "function " + this->SignatureText(type);
        case ARRAY: {
            uint32_t element = 0;
            uint64_t count = 0;
            this->ArrayOf(type, element, count);
            return this->TypeName(element) + "[" + std::to_string(count) + "]";
        }
        case BITFIELD:
            return this->TypeName(in.Get<uint32_t>());
        case CLASS:
        case STRUCTURE:
        case UNION:
        case ENUM:
            return HeadOf(record->kind, record->data).name;
        default:
            return "?" + std::to_string(record->kind);
    }
}

uint64_t Pdb::TypeSize(uint32_t type) const {
    if (type < FIRST) {
        const Basic* basic = BasicOf(type);
        return type & 0xF00 ? 8 : basic ? basic->size : 0;
    }

    const Record* record = this->Type(this->Whole(type));

    if (!record) {
        return 0;
    }

    Reader in{ record->data };

    switch (record->kind) {
        case MODIFIER:
        case BITFIELD:
            return this->TypeSize(in.Get<uint32_t>());
        case POINTER:
            in.Skip(4);
            return in.Get<uint32_t>() >> 13 & 0x3F;
        case ARRAY:
            in.Skip(8);
            return in.Number();
        case CLASS:
        case STRUCTURE:
        case UNION:
            return HeadOf(record->kind, record->data).size;
        case ENUM: {
            uint32_t underlying = 0;
            this->EnumOf(type, underlying);
            return this->TypeSize(underlying);
        }
        default:
            return 0;
    }
}

Pdb::Signature Pdb::SignatureOf(uint32_t type) const {
    Signature out;
    const Record* record = this->Type(type);

    if (!record || (record->kind != PROCEDURE && record->kind != MFUNCTION)) {
        return out;
    }

    Reader in{ record->data };
    out.result = in.Get<uint32_t>();

    if (record->kind == MFUNCTION) {
        in.Skip(4);
        const uint32_t self = in.Get<uint32_t>();

        if (self) {
            out.isMember = true;
            out.arguments.push_back(self);
        }
    }

    in.Skip(4);
    const Record* list = this->Type(in.Get<uint32_t>());

    if (list && list->kind == ARGLIST) {
        Reader arguments{ list->data };
        const uint32_t count = arguments.Get<uint32_t>();

        for (uint32_t i = 0; i < count; i++) {
            const uint32_t argument = arguments.Get<uint32_t>();

            if (argument) {
                out.arguments.push_back(argument);
            } else {
                out.isVariadic = true;
            }
        }
    }

    return out;
}

// The fields of a class at `start` of the one that is passed, without their names, which a call does not carry:
// "int 0, float[2] 4, C3Vector 12 {float 12, float 16, float 20}".
std::string Pdb::FieldsText(const Class& one, uint64_t start) const {
    std::string text;

    for (const Field& field : one.fields) {
        const uint64_t offset = start + field.offset;
        std::string dimensions;
        bool ignored = false;
        uint32_t type = this->WithoutConst(field.type, ignored);
        uint32_t element = 0;
        uint64_t count = 0;

        while (this->ArrayOf(type, element, count)) {
            dimensions += "[" + std::to_string(count) + "]";
            type = this->WithoutConst(element, ignored);
        }

        const Class* const inside = this->ClassByValue(type);
        text += (text.empty() ? "" : ", ") + this->TypeName(type) + dimensions + " " + std::to_string(offset);
        uint32_t underlying = 0;
        text += field.bits ? "." + std::to_string(field.firstBit) + ":" + std::to_string(field.bits) : this->EnumOf(type, underlying) ? ":" + std::to_string(this->TypeSize(type)) : "";

        // Of several classes of one name, which one it is the .pdb does not tell: its name must do.
        if (inside && !this->IsAmbiguous(inside->name) && this->m_open.insert(inside).second) {
            text += " {" + this->FieldsText(*inside, offset) + "}";
            this->m_open.erase(inside);
        }
    }

    return text;
}

std::string Pdb::SignatureText(uint32_t type) const {
    if (const auto known = this->m_signatures.find(type); known != this->m_signatures.end() && this->m_open.empty()) {
        return known->second;
    }

    const Signature signature = this->SignatureOf(type);
    std::string text = this->TypeName(signature.result) + " (";

    for (size_t i = 0; i < signature.arguments.size(); i++) {
        text += (i ? ", " : "") + this->TypeName(signature.arguments[i]);
    }

    text += signature.isVariadic ? ", ...)" : ")";
    std::vector<uint32_t> parts = signature.arguments;
    parts.insert(parts.begin(), signature.result);
    std::unordered_set<std::string> told;
    std::string how;

    for (const uint32_t part : parts) {
        int kind = 0;
        bool ignored = false;
        const uint32_t plain = this->WithoutConst(part, ignored);
        uint32_t underlying = 0;
        const Passed passed = this->PassedOf(plain);
        this->Pointed(plain, kind, ignored);

        const bool isEnum = this->EnumOf(plain, underlying);
        const std::string name = this->TypeName(plain);
        const uint64_t size = this->TypeSize(plain);

        // Two enums of one name are told apart by their size.
        if (kind || (!passed.one && !isEnum) || !told.insert(name + (isEnum ? std::to_string(size) : "")).second) {
            continue;
        }

        how += (how.empty() ? "" : ", ") + name;

        if (passed.one && this->IsAmbiguous(name)) {
            how += passed.isInDoubt ? " by bytes or by address" : " by address";
            continue;
        }

        how += passed.isAddress && !passed.isInDoubt ? " by address" : " " + std::to_string(size) + (size == 1 ? " byte" : " bytes") + (passed.isInDoubt ? " or by address" : "");

        if (passed.one && (!passed.isAddress || passed.isInDoubt) && this->m_open.insert(passed.one).second) {
            std::string fields = this->FieldsText(*passed.one, 0);
            this->m_open.erase(passed.one);

            if (fields.size() > LONGEST_FIELDS) {
                char number[20];
                snprintf(number, sizeof(number), "%016llX", static_cast<unsigned long long>(HookList::Hash(fields)));
                fields = number;
            }

            how += " {" + fields + "}";
        }
    }

    text += how.empty() ? "" : " [" + how + "]";

    if (this->m_open.empty()) {
        this->m_signatures.emplace(type, text);
    }

    return text;
}

// Whether a method of a class is a destructor, or a constructor from another object of the class. What more it takes may have a default,
// which the .pdb does not tell.
bool Pdb::IsCopy(const std::string& method, uint32_t type, const Class& of) const {
    if (method[0] == '~') {
        return true;
    }

    const size_t start = OwnNameAt(of.name);
    const Signature signature = this->SignatureOf(type);

    if (method.substr(0, method.find('<')) != of.name.substr(start, of.name.find('<', start) - start) || signature.arguments.size() < 2) {
        return false;
    }

    int kind = 0;
    bool isConst = false;
    const uint32_t to = this->Pointed(signature.arguments[1], kind, isConst);
    const Record* const record = this->Type(to);
    return kind == 2 && record && IsClass(record->kind) && this->TypeName(to) == of.name;
}

Pdb::Passing Pdb::PassingOf(const Class& one) const {
    // Two classes of one name in two files can seem to hold themselves: asked again on the way, such a one is not known.
    const auto [known, isNew] = this->m_passings.emplace(&one, Passing::Unsure);

    if (!isNew) {
        return known->second;
    }

    Passing out = one.declaresCopy ? Passing::Unsure : Passing::Plain;

    // The registers of 16 bytes in Windows' CONTEXT must lie on a multiple of 16, which only their owner sees to.
    if (one.hasVtable || one.name == "_M128A") {
        out = Passing::Own;
    }

    if (one.declaresCopy && !one.name.compare(0, 10, "std::__1::")) {
        const std::string own = one.name.substr(OwnNameAt(one.name));
        const bool isHolding = std::any_of(std::begin(HOLDING), std::end(HOLDING), [&](const char* name) { return !one.name.compare(10, strlen(name), name); });
        const bool isOwning = std::any_of(std::begin(OWNING), std::end(OWNING), [&](const std::string& name) { return own.substr(0, own.find('<') + 1) == name || own == name; });
        out = isHolding ? Passing::Plain : isOwning ? Passing::Own : out;
    }

    for (const Field& field : one.fields) {
        int kind = 0;
        bool isConst = false;
        this->Pointed(field.type, kind, isConst);

        // The class of an array too.
        if (const Class* const inside = kind ? nullptr : this->ClassOf(field.type, false)) {
            Passing its = this->PassingOf(*inside);

            // One of several classes of this name: known when they all go the same way.
            if (const auto forms = this->m_ambiguous.find(inside->name); forms != this->m_ambiguous.end()) {
                for (const uint32_t form : forms->second) {
                    const Class* const other = this->ClassOf(form, false);
                    its = other && this->PassingOf(*other) == its ? its : Passing::Unsure;
                }
            }

            out = its == Passing::Own || out == Passing::Own ? Passing::Own : its == Passing::Unsure ? its : out;
        }
    }

    this->m_passings[&one] = out;
    return out;
}

const Pdb::Class* Pdb::ClassByValue(uint32_t type) const {
    int kind = 0;
    bool ignored = false;
    this->Pointed(type, kind, ignored);
    uint32_t element = 0;
    uint64_t count = 0;
    return kind || this->ArrayOf(this->WithoutConst(type, ignored), element, count) ? nullptr : this->ClassOf(type, false);
}

Pdb::Passed Pdb::PassedOf(uint32_t type) const {
    Passed out{ this->ClassByValue(type) };

    if (!out.one) {
        return out;
    }

    // A call carries any other size by an address, whatever the class.
    const auto isRegister = [](const Class& one) { return one.size == 1 || one.size == 2 || one.size == 4 || one.size == 8; };
    const auto forms = this->m_ambiguous.find(out.one->name);

    if (forms == this->m_ambiguous.end()) {
        const Passing passing = this->PassingOf(*out.one);
        out.isAddress = passing != Passing::Plain;
        out.isInDoubt = passing == Passing::Unsure && isRegister(*out.one);
        return out;
    }

    // Which of its forms this is, the .pdb does not tell.
    out.isAddress = true;

    for (const uint32_t form : forms->second) {
        const Class* const one = this->ClassOf(form, false);
        out.isInDoubt |= one && isRegister(*one) && this->PassingOf(*one) != Passing::Own;
    }

    return out;
}

bool Pdb::IsAmbiguous(const std::string& name) const {
    return this->m_ambiguous.count(name) != 0;
}

bool Pdb::IsHidden(const Class& of, const Field& field) const {
    const uint64_t size = this->TypeSize(field.type);

    // Not when the fields that follow it are the parts of the larger one: they say more.
    return !field.isBase && std::any_of(of.fields.begin(), of.fields.end(), [&](const Field& other) {
        const uint64_t end = other.offset + this->TypeSize(other.type);
        return !other.isBase && other.offset == field.offset && end > field.offset + size &&
               std::none_of(of.fields.begin(), of.fields.end(), [&](const Field& part) { return part.offset > field.offset && part.offset < end; });
    });
}

bool Pdb::IsFunction(uint32_t type) const {
    const Record* const record = this->Type(type);
    return record && (record->kind == PROCEDURE || record->kind == MFUNCTION);
}

void Pdb::ReadFields(uint32_t list, Class& out) const {
    const Record* record = this->Type(list);

    if (!record || record->kind != FIELDLIST) {
        return;
    }

    Reader in{ record->data };

    while (!in.Done()) {
        if (in.data[in.at] >= 0xF0) {
            in.at++;
            continue;
        }

        const uint16_t kind = in.Get<uint16_t>();

        switch (kind) {
            case BCLASS: {
                in.Skip(2);
                const uint32_t type = in.Get<uint32_t>();
                const uint32_t offset = static_cast<uint32_t>(in.Number());
                out.fields.push_back({ this->TypeName(type), type, offset, true, 0, 0 });
                break;
            }
            case VBCLASS:
            case IVBCLASS:
                out.hasVtable = true; // it finds the base by it
                in.Skip(10);
                in.Number();
                in.Number();
                break;
            case INDEX:
                in.Skip(2);
                this->ReadFields(in.Get<uint32_t>(), out);
                break;
            case VFUNCTAB:
                in.Skip(6);
                out.hasVtable = true;
                break;
            case ENUMERATE:
                in.Skip(2);
                in.Number();
                in.Text();
                break;
            case MEMBER: {
                in.Skip(2);
                uint32_t type = in.Get<uint32_t>();
                const uint32_t offset = static_cast<uint32_t>(in.Number());
                uint32_t bits = 0;
                uint32_t firstBit = 0;

                if (const Record* field = this->Type(type); field && field->kind == BITFIELD) {
                    Reader part{ field->data };
                    type = part.Get<uint32_t>();
                    bits = part.Get<uint8_t>();
                    firstBit = part.Get<uint8_t>();
                }

                const std::string name = in.Text();
                out.fields.push_back({ name, type, offset, false, bits, firstBit });
                break;
            }
            case METHOD: {
                in.Skip(2);
                const Record* const forms = this->Type(in.Get<uint32_t>());
                const std::string name = in.Text();

                if (forms && forms->kind == METHODLIST) {
                    for (Reader form{ forms->data }; !form.Done();) {
                        const uint16_t how = form.Get<uint16_t>() >> 2 & 7;
                        form.Skip(2);
                        out.declaresCopy |= this->IsCopy(name, form.Get<uint32_t>(), out);
                        form.Skip(how == 4 || how == 6 ? 4 : 0);
                    }
                }

                break;
            }
            case STMEMBER:
            case NESTTYPE:
                in.Skip(6);
                in.Text();
                break;
            case ONEMETHOD: {
                const uint16_t how = in.Get<uint16_t>() >> 2 & 7;
                const uint32_t type = in.Get<uint32_t>();
                in.Skip(how == 4 || how == 6 ? 4 : 0);
                out.declaresCopy |= this->IsCopy(in.Text(), type, out);
                break;
            }
            default:
                return;
        }
    }
}

const Pdb::Class* Pdb::ClassOf(uint32_t type, bool throughPointers) const {
    bool ignored = false;
    type = this->WithoutConst(type, ignored);

    for (int kind = 1; throughPointers && kind;) {
        type = this->Pointed(type, kind, ignored);
    }

    uint32_t element = 0;
    uint64_t count = 0;

    while (this->ArrayOf(type, element, count)) {
        type = this->WithoutConst(element, ignored);
    }

    type = this->Whole(type);
    const Record* record = this->Type(type);

    if (!record || !IsClass(record->kind)) {
        return nullptr;
    }

    const Head head = HeadOf(record->kind, record->data);

    if (head.properties & 0x80) {
        return nullptr;
    }

    auto found = this->m_classes.find(type);

    if (found == this->m_classes.end()) {
        Class made;
        made.name = head.name;
        made.size = head.size;
        made.isUnion = record->kind == UNION;
        this->ReadFields(head.fields, made);
        found = this->m_classes.emplace(type, std::move(made)).first;
    }

    return &found->second;
}

const Pdb::Class* Pdb::ClassNamed(const std::string& name) const {
    auto found = this->m_whole.find(name);
    return found == this->m_whole.end() ? nullptr : this->ClassOf(found->second, false);
}

uint64_t Pdb::FieldsHash(const Class& one, uint64_t hash) const {
    for (const Field& field : one.fields) {
        hash = HookList::Hash(field.name + " " + this->TypeName(field.type) + " " + std::to_string(this->TypeSize(field.type)) + " " + std::to_string(field.offset) + " " + std::to_string(field.firstBit) + ";", hash);

        if (const Class* const base = field.isBase ? this->ClassOf(field.type, false) : nullptr) {
            hash = this->FieldsHash(*base, hash);
        }
    }

    return hash;
}

uint64_t Pdb::Layout(uint32_t type) const {
    const Signature signature = this->SignatureOf(type);
    std::vector<uint32_t> parts = signature.arguments;
    parts.push_back(signature.result);
    uint64_t hash = HookList::Hash("");

    for (const uint32_t part : parts) {
        if (const Class* found = this->ClassOf(part, true)) {
            hash = this->FieldsHash(*found, HookList::Hash(found->name + " " + std::to_string(found->size), hash));
        }
    }

    return hash;
}

std::string Pdb::IdName(uint32_t index, uint32_t& type) const {
    const Record* record = this->Id(index);

    if (!record) {
        return "";
    }

    Reader in{ record->data };
    const uint32_t scope = in.Get<uint32_t>();
    type = in.Get<uint32_t>();

    if (record->kind == MFUNC_ID) {
        return this->TypeName(scope) + "::" + in.Text();
    }

    if (record->kind != FUNC_ID) {
        return "";
    }

    std::string prefix;

    if (const Record* parent = this->Id(scope); parent && parent->kind == STRING_ID) {
        Reader text{ parent->data };
        text.Skip(4);
        prefix = text.Text() + "::";
    }

    return prefix + in.Text();
}

void Pdb::ReadModule(std::span<const uint8_t> stream, uint32_t symbolsSize, uint32_t oldLinesSize, uint32_t linesSize, std::span<const uint8_t> names) {
    const size_t first = this->functions.size();
    Reader symbols{ stream.subspan(0, std::min<size_t>(symbolsSize, stream.size())) };
    symbols.Skip(4);
    bool isAtHead = false; // before the first block of a function: its own parameters stand there

    while (symbols.at + 4 <= symbols.data.size()) {
        const uint16_t length = symbols.Get<uint16_t>();

        if (length < 2 || symbols.at + length > symbols.data.size()) {
            break;
        }

        Reader in{ symbols.data.subspan(symbols.at, length) };
        const uint16_t kind = in.Get<uint16_t>();
        symbols.Skip(length);

        if (kind == S_GPROC32 || kind == S_LPROC32 || kind == S_GPROC32_ID || kind == S_LPROC32_ID) {
            in.Skip(12);
            Function function{};
            function.size = in.Get<uint32_t>();
            in.Skip(8);
            function.type = in.Get<uint32_t>();
            function.offset = in.Get<uint32_t>();
            function.section = in.Get<uint16_t>();
            function.isNeverCopied = in.Get<uint8_t>() & 0x40; // CV_PFLAG_NOINLINE
            function.name = in.Text();

            if (kind == S_GPROC32_ID || kind == S_LPROC32_ID) {
                this->IdName(function.type, function.type);
            }

            this->functions.push_back(std::move(function));
            isAtHead = true;
        } else if (kind == S_LOCAL && isAtHead) {
            const uint32_t type = in.Get<uint32_t>();

            if (in.Get<uint16_t>() & 1) {
                this->functions.back().parameters.push_back({ in.Text(), type });
            }
        } else if (kind == S_BLOCK32 || kind == S_END) {
            isAtHead = false;
        } else if (kind == S_INLINESITE && this->functions.size() > first) {
            isAtHead = false;
            in.Skip(8);
            uint32_t type = 0;
            std::string name = this->IdName(in.Get<uint32_t>(), type);

            if (!name.empty()) {
                this->copies.push_back({ std::move(name), this->SignatureText(type), this->functions.back().name });
            }
        }
    }

    // The first line of each function, and the file it is in.
    std::map<std::pair<uint32_t, uint32_t>, size_t> starts;

    for (size_t i = first; i < this->functions.size(); i++) {
        starts[{ this->functions[i].section, this->functions[i].offset }] = i;
    }

    const size_t linesAt = static_cast<size_t>(symbolsSize) + oldLinesSize;

    if (linesAt >= stream.size()) {
        return;
    }

    const std::span<const uint8_t> lines = stream.subspan(linesAt, std::min<size_t>(linesSize, stream.size() - linesAt));
    std::span<const uint8_t> files;

    for (int pass = 0; pass < 2; pass++) {
        Reader parts{ lines };

        while (parts.at + 8 <= lines.size()) {
            const uint32_t kind = parts.Get<uint32_t>();
            const uint32_t length = parts.Get<uint32_t>();

            if (parts.at + length > lines.size()) {
                break;
            }

            const std::span<const uint8_t> part = lines.subspan(parts.at, length);
            parts.Skip(length);
            parts.Align();

            if (pass == 0 && kind == 0xF4) {
                files = part;
            } else if (pass == 1 && kind == 0xF2) {
                Reader in{ part };
                const uint32_t offset = in.Get<uint32_t>();
                const uint32_t section = in.Get<uint16_t>();
                in.Skip(6);
                auto found = starts.find({ section, offset });

                if (found == starts.end()) {
                    continue;
                }

                const uint32_t file = in.Get<uint32_t>();
                in.Skip(8 + 4);
                Function& function = this->functions[found->second];
                function.line = in.Get<uint32_t>() & 0xFFFFFF;
                Reader sum{ files };
                sum.Skip(file);
                const uint32_t name = sum.Get<uint32_t>();

                if (name < names.size()) {
                    Reader text{ names };
                    text.Skip(name);
                    function.file = text.Text();
                }
            }
        }
    }
}

bool Pdb::Load(const char* path, std::string& error) {
    FILE* const file = fopen(path, "rb");

    if (!file) {
        error = std::string("cannot open ") + path;
        return false;
    }

    std::vector<uint8_t> bytes;
    std::error_code failed;
    const uintmax_t size = std::filesystem::file_size(path, failed);
    bytes.resize(failed ? 0 : static_cast<size_t>(size));
    const bool whole = fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
    fclose(file);

    if (!whole || bytes.size() < 56 || memcmp(bytes.data(), "Microsoft C/C++ MSF 7.00\r\n\x1A" "DS", 29)) {
        error = std::string(path) + " is no .pdb";
        return false;
    }

    Reader head{ bytes };
    head.Skip(32);
    const uint32_t blockSize = head.Get<uint32_t>();
    head.Skip(8);
    const uint32_t directorySize = head.Get<uint32_t>();
    head.Skip(4);
    const uint32_t mapBlock = head.Get<uint32_t>();

    auto gather = [&](Reader& blocks, uint32_t size) {
        std::vector<uint8_t> out;
        out.reserve(size);

        while (out.size() < size) {
            const size_t at = static_cast<size_t>(blocks.Get<uint32_t>()) * blockSize;
            const size_t part = std::min<size_t>(blockSize, size - out.size());

            if (at + part > bytes.size()) {
                out.resize(size);
                break;
            }

            out.insert(out.end(), bytes.begin() + at, bytes.begin() + at + part);
        }

        return out;
    };

    Reader map{ bytes };
    map.Skip(static_cast<size_t>(mapBlock) * blockSize);
    const std::vector<uint8_t> directory = gather(map, directorySize);
    Reader in{ directory };
    std::vector<uint32_t> sizes(in.Get<uint32_t>());

    for (uint32_t& size : sizes) {
        size = in.Get<uint32_t>();
    }

    for (const uint32_t size : sizes) {
        this->m_streams.push_back(size == 0xFFFFFFFF ? std::vector<uint8_t>{} : gather(in, size));
    }

    if (this->m_streams.size() < 5) {
        error = std::string(path) + " has no types";
        return false;
    }

    // Who this .pdb belongs to, and the streams with a name.
    Reader info{ this->m_streams[1] };
    info.Skip(8);
    this->age = info.Get<uint32_t>();

    for (uint8_t& byte : this->identity) {
        byte = info.Get<uint8_t>();
    }

    const uint32_t namesSize = info.Get<uint32_t>();
    const size_t namesAt = info.at;
    info.Skip(namesSize);
    info.Skip(8);
    info.Skip(info.Get<uint32_t>() * size_t{ 4 });
    info.Skip(info.Get<uint32_t>() * size_t{ 4 });
    std::span<const uint8_t> names;

    while (!info.Done()) {
        Reader key{ this->m_streams[1] };
        key.Skip(namesAt + info.Get<uint32_t>());
        const uint32_t stream = info.Get<uint32_t>();

        if (key.Text() == "/names" && stream < this->m_streams.size()) {
            names = std::span<const uint8_t>(this->m_streams[stream]).subspan(12);
            break;
        }
    }

    auto records = [](const std::vector<uint8_t>& stream, std::vector<Record>& out) {
        Reader types{ stream };
        types.Skip(4);
        types.at = types.Get<uint32_t>();

        while (types.at + 4 <= stream.size()) {
            const uint16_t length = types.Get<uint16_t>();
            const uint16_t kind = types.Get<uint16_t>();

            if (length < 2 || types.at + length - 2 > stream.size()) {
                break;
            }

            out.push_back({ kind, std::span<const uint8_t>(stream).subspan(types.at, length - 2u) });
            types.Skip(length - 2u);
        }
    };

    records(this->m_streams[2], this->m_types);
    records(this->m_streams[4], this->m_ids);

    for (size_t i = 0; i < this->m_types.size(); i++) {
        const Record& record = this->m_types[i];

        if (IsClass(record.kind) || record.kind == ENUM) {
            const Head head = HeadOf(record.kind, record.data);

            if (!(head.properties & 0x80)) {
                const auto [first, isNew] = this->m_whole.emplace(head.name, static_cast<uint32_t>(i) + FIRST);

                if (!isNew) {
                    const Record& other = this->m_types[first->second - FIRST];
                    const Head same = HeadOf(other.kind, other.data);

                    if (same.size != head.size || same.fields != head.fields) {
                        std::vector<uint32_t>& forms = this->m_ambiguous[head.name];

                        if (forms.empty()) {
                            forms.push_back(first->second);
                        }

                        forms.push_back(static_cast<uint32_t>(i) + FIRST);
                    }
                }
            }
        }
    }

    Reader dbi{ this->m_streams[3] };
    dbi.Skip(24);
    const uint32_t modulesSize = dbi.Get<uint32_t>();
    dbi.at = 64;

    while (dbi.at + 64 <= 64 + static_cast<size_t>(modulesSize)) {
        dbi.Skip(34);
        const uint16_t stream = dbi.Get<uint16_t>();
        const uint32_t symbolsSize = dbi.Get<uint32_t>();
        const uint32_t oldLinesSize = dbi.Get<uint32_t>();
        const uint32_t linesSize = dbi.Get<uint32_t>();
        dbi.Skip(16);
        dbi.Text();
        dbi.Text();
        dbi.Align();

        if (stream < this->m_streams.size()) {
            this->ReadModule(this->m_streams[stream], symbolsSize, oldLinesSize, linesSize, names);
        }
    }

    return true;
}
