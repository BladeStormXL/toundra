#include "engine/graphics/device/modern-programs/SpirvFields.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include "engine/graphics/device/modern-programs/Bytes.h"
#include "engine/graphics/device/modern-programs/SpirvModule.h"

namespace ModernPrograms {

using namespace Spirv;

namespace {

constexpr uint32_t NUMBER_BYTES = 4;
constexpr uint32_t ROW_NUMBERS = 4;
/// How far a decision is followed back. The translator gives a few steps; a field that is further away is left out.
/// What was left out so is kept as an answer: a decision nearer to the same field may then not find it either.
constexpr uint32_t MOST_STEPS = 64;

/// The operations whose result is known when all they take is: comparisons, whole numbers, truth values, conversions. The ids they
/// take are all their words from the fourth on.
bool IsFollowed(spv::Op op) {
    switch (op) {
        case spv::Op::OpBitcast:
        case spv::Op::OpConvertFToU:
        case spv::Op::OpConvertFToS:
        case spv::Op::OpConvertSToF:
        case spv::Op::OpConvertUToF:
        case spv::Op::OpSNegate:
        case spv::Op::OpIAdd:
        case spv::Op::OpISub:
        case spv::Op::OpIMul:
        case spv::Op::OpNot:
        case spv::Op::OpBitwiseAnd:
        case spv::Op::OpBitwiseOr:
        case spv::Op::OpBitwiseXor:
        case spv::Op::OpShiftLeftLogical:
        case spv::Op::OpShiftRightLogical:
        case spv::Op::OpShiftRightArithmetic:
        case spv::Op::OpLogicalAnd:
        case spv::Op::OpLogicalOr:
        case spv::Op::OpLogicalNot:
        case spv::Op::OpLogicalEqual:
        case spv::Op::OpLogicalNotEqual:
        case spv::Op::OpSelect:
        case spv::Op::OpIEqual:
        case spv::Op::OpINotEqual:
        case spv::Op::OpUGreaterThan:
        case spv::Op::OpUGreaterThanEqual:
        case spv::Op::OpULessThan:
        case spv::Op::OpULessThanEqual:
        case spv::Op::OpSGreaterThan:
        case spv::Op::OpSGreaterThanEqual:
        case spv::Op::OpSLessThan:
        case spv::Op::OpSLessThanEqual:
        case spv::Op::OpFOrdEqual:
        case spv::Op::OpFOrdNotEqual:
        case spv::Op::OpFOrdLessThan:
        case spv::Op::OpFOrdLessThanEqual:
        case spv::Op::OpFOrdGreaterThan:
        case spv::Op::OpFOrdGreaterThanEqual:
        case spv::Op::OpFUnordEqual:
        case spv::Op::OpFUnordNotEqual:
        case spv::Op::OpFUnordLessThan:
        case spv::Op::OpFUnordLessThanEqual:
        case spv::Op::OpFUnordGreaterThan:
        case spv::Op::OpFUnordGreaterThanEqual:
            return true;
        default:
            return false;
    }
}

/// The operations on truth values, one of which may be known and settle the result.
bool IsLogic(spv::Op op) {
    return op == spv::Op::OpLogicalAnd || op == spv::Op::OpLogicalOr || op == spv::Op::OpLogicalNot || op == spv::Op::OpLogicalEqual || op == spv::Op::OpLogicalNotEqual;
}

/// What an id is worth to a decision.
enum class Worth : uint8_t {
    Unknown,
    /// Of the pixel, of a texture, of a field that is not offered, or made by an operation that is not followed.
    Varies,
    Constant,
    /// Made of fields, and of constants.
    Fields,
};

/// A word of the module that uses a field in front of a decision.
struct Use {
    size_t word = 0;
    uint32_t id = 0;
};

/**
 * What the decisions of a module are made of.
 */
class Reader {
    public:
    /// @param offers  the fields that count; without a list, all of them do
    Reader(std::span<const uint32_t> words, uint32_t set, uint32_t binding, std::optional<std::span<const FieldOffer>> offers) :
        m_words(words), m_set(set), m_binding(binding), m_offers(offers) {}

    bool Read(std::string* reason);

    /// The field an id is the value of, if it is one, 32 bits wide.
    std::optional<FieldPlace> FieldOf(uint32_t id, uint32_t steps = 0) const;

    uint32_t TypeOf(uint32_t id) const { return this->Defined(id)[1]; }

    /// The word where the instruction that gives an id starts; 0 for none.
    size_t DefinedAt(uint32_t id) const { return id < this->m_definedAt.size() ? this->m_definedAt[id] : 0; }

    /// By word.
    std::vector<Use> uses;
    Decisions decisions;
    uint32_t boolType = 0;
    size_t firstDecoration = 0;
    size_t firstFunction = 0;

    private:
    /// What one decision is made of.
    struct Decision {
        /// By register and byte.
        std::set<std::pair<uint32_t, uint32_t>> fields;
        /// The ids that were gone through: one that serves twice is gone through once.
        std::set<uint32_t> seen;
    };

    Instruction At(size_t at) const { return { static_cast<spv::Op>(this->m_words[at] & 0xFFFF), this->m_words.subspan(at, this->m_words[at] >> 16) }; }

    Instruction Defined(uint32_t id) const {
        const size_t at = this->DefinedAt(id);
        return at != 0 ? this->At(at) : Instruction{ spv::Op::OpNop, {} };
    }

    Instruction Defined(uint32_t id, spv::Op op) const {
        const Instruction i = this->Defined(id);
        return i.op == op ? i : Instruction{ spv::Op::OpNop, {} };
    }

    /// The value of a constant of 32 bits.
    std::optional<uint32_t> Constant(uint32_t id) const {
        const Instruction i = this->Defined(id, spv::Op::OpConstant);
        return i.Count() == 4 ? std::optional(i[3]) : std::nullopt;
    }

    bool IsNumber(uint32_t type) const { return std::ranges::binary_search(this->m_numberTypes, type); }

    /// The register and the row a pointer into a block goes to, and its number when it goes to one.
    std::optional<FieldPlace> PlaceOf(uint32_t pointer, bool ofNumber) const;

    bool IsOffered(const FieldPlace& field) const {
        return !this->m_offers || std::ranges::any_of(*this->m_offers, [&](const FieldOffer& offer) { return offer.place == field; });
    }

    Worth WorthOf(uint32_t id, uint32_t steps);
    /// Notes the uses of the fields that word @p word names, itself or through what it is made of.
    ///
    /// @param steps  from the decision to the word: past MOST_STEPS nothing is noted
    void Take(size_t word, Decision& decision, uint32_t steps);
    /// The same for a decision: what is known of it, all or parts.
    void TakeKnown(size_t word, Decision& decision, uint32_t steps);

    std::span<const uint32_t> m_words;
    uint32_t m_set;
    uint32_t m_binding;
    std::optional<std::span<const FieldOffer>> m_offers;
    std::vector<size_t> m_definedAt;
    std::vector<Worth> m_worth;
    /// The types of one number of 32 bits, in order.
    std::vector<uint32_t> m_numberTypes;
    uint32_t m_records = 0;
    std::set<size_t> m_taken;
};

std::optional<FieldPlace> Reader::PlaceOf(uint32_t pointer, bool ofNumber) const {
    // Of the block: member 0, the row, and the number of the row when the pointer goes to one.
    const Instruction chain = this->Defined(pointer);

    if ((chain.op != spv::Op::OpAccessChain && chain.op != spv::Op::OpInBoundsAccessChain) || chain.Count() != (ofNumber ? 7u : 6u)) {
        return std::nullopt;
    }

    // Of the record: the member that holds the address.
    const Instruction address = this->Defined(this->Defined(chain[3], spv::Op::OpBitcast)[3], spv::Op::OpLoad);
    const Instruction member = this->Defined(address[3], spv::Op::OpAccessChain);
    const auto first = this->Constant(chain[4]);
    const auto row = this->Constant(chain[5]);
    const auto number = ofNumber ? this->Constant(chain[6]) : std::optional(0u);
    const auto blockRegister = this->Constant(member[4]);

    if (this->m_records == 0 || member.Count() != 5 || member[3] != this->m_records || !blockRegister || first != 0u || !row || !number || *number >= ROW_NUMBERS) {
        return std::nullopt;
    }

    return FieldPlace{ *blockRegister, (*row * ROW_NUMBERS + *number) * NUMBER_BYTES };
}

std::optional<FieldPlace> Reader::FieldOf(uint32_t id, uint32_t steps) const {
    const Instruction i = this->Defined(id);

    if (steps >= MOST_STEPS || !this->IsNumber(i[1])) {
        return std::nullopt;
    }

    switch (i.op) {
        case spv::Op::OpBitcast:
            return this->FieldOf(i[3], steps + 1);
        case spv::Op::OpLoad:
            return this->PlaceOf(i[3], true);
        case spv::Op::OpCompositeExtract: {
            auto place = i.Count() == 5 && i[4] < ROW_NUMBERS ? this->PlaceOf(this->Defined(i[3], spv::Op::OpLoad)[3], false) : std::nullopt;

            if (place) {
                place->byteOffset += i[4] * NUMBER_BYTES;
            }

            return place;
        }
        default:
            return std::nullopt;
    }
}

Worth Reader::WorthOf(uint32_t id, uint32_t steps) {
    if (id >= this->m_worth.size() || steps >= MOST_STEPS) {
        return Worth::Varies;
    }

    if (this->m_worth[id] != Worth::Unknown) {
        return this->m_worth[id];
    }

    const Instruction i = this->Defined(id);
    Worth worth = Worth::Varies;

    if (i.op == spv::Op::OpConstant || i.op == spv::Op::OpConstantTrue || i.op == spv::Op::OpConstantFalse || i.op == spv::Op::OpConstantNull) {
        worth = Worth::Constant;
    } else if (const auto field = this->FieldOf(id)) {
        worth = this->IsOffered(*field) ? Worth::Fields : Worth::Varies;
    } else if (IsFollowed(i.op) && i.Count() > 3) {
        worth = Worth::Constant;

        for (size_t word = 3; word < i.Count() && worth != Worth::Varies; word++) {
            const Worth of = this->WorthOf(i[word], steps + 1);
            worth = of == Worth::Varies ? of : std::max(worth, of);
        }
    }

    this->m_worth[id] = worth;
    return worth;
}

void Reader::Take(size_t word, Decision& decision, uint32_t steps) {
    if (steps >= MOST_STEPS) {
        return;
    }

    const uint32_t id = this->m_words[word];

    if (const auto field = this->FieldOf(id)) {
        decision.fields.insert({ field->blockRegister, field->byteOffset });

        if (this->m_taken.insert(word).second) {
            this->uses.push_back({ word, id });
        }

        return;
    }

    if (this->WorthOf(id, 0) == Worth::Fields && decision.seen.insert(id).second) {
        for (size_t next = 3; next < this->Defined(id).Count(); next++) {
            this->Take(this->DefinedAt(id) + next, decision, steps + 1);
        }
    }
}

void Reader::TakeKnown(size_t word, Decision& decision, uint32_t steps) {
    if (steps >= MOST_STEPS) {
        return;
    }

    const uint32_t id = this->m_words[word];

    if (this->WorthOf(id, 0) == Worth::Fields) {
        this->Take(word, decision, steps);
        return;
    }

    const Instruction i = this->Defined(id);

    if (IsLogic(i.op) && decision.seen.insert(id).second) {
        for (size_t next = 3; next < i.Count(); next++) {
            this->TakeKnown(this->DefinedAt(id) + next, decision, steps + 1);
        }
    }
}

bool Reader::Read(std::string* reason) {
    if (this->m_words.size() < HEADER_WORDS || this->m_words[BOUND_WORD] > MOST_IDS) {
        return Refuse(reason, "the translated program is not whole");
    }

    this->m_definedAt.resize(this->m_words[BOUND_WORD]);
    this->m_worth.resize(this->m_words[BOUND_WORD], Worth::Unknown);

    // The words that hold what decides.
    std::vector<size_t> deciding;
    std::map<uint32_t, uint32_t> setOf;
    std::map<uint32_t, uint32_t> bindingOf;
    bool shortInstruction = false;
    size_t next = HEADER_WORDS;

    const bool whole = ForEachInstruction(this->m_words, [&](const Instruction& i) {
        const size_t at = next;
        next += i.Count();
        uint32_t gives = 0;

        if (i.Count() < FewestWords(i.op)) {
            shortInstruction = true;
            return false;
        }

        switch (i.op) {
            case spv::Op::OpDecorate:
            case spv::Op::OpMemberDecorate:
                this->firstDecoration = this->firstDecoration == 0 ? at : this->firstDecoration;

                if (i.op == spv::Op::OpDecorate && i[2] == Word(spv::Decoration::DescriptorSet)) {
                    setOf[i[1]] = i[3];
                } else if (i.op == spv::Op::OpDecorate && i[2] == Word(spv::Decoration::Binding)) {
                    bindingOf[i[1]] = i[3];
                }

                break;
            case spv::Op::OpTypeBool:
                this->boolType = i[1];
                break;
            case spv::Op::OpTypeInt:
            case spv::Op::OpTypeFloat:
                if (i[2] == 32) {
                    this->m_numberTypes.push_back(i[1]);
                }

                break;
            case spv::Op::OpVariable:
                if (i[3] == Word(spv::StorageClass::Uniform) && setOf.contains(i[2]) && setOf[i[2]] == this->m_set && bindingOf.contains(i[2]) && bindingOf[i[2]] == this->m_binding) {
                    this->m_records = i[2];
                }

                break;
            case spv::Op::OpFunction:
                this->firstFunction = this->firstFunction == 0 ? at : this->firstFunction;
                break;
            case spv::Op::OpBranchConditional:
            case spv::Op::OpSwitch:
                deciding.push_back(at + 1);
                break;
            case spv::Op::OpSelect:
                deciding.push_back(at + 3);
                gives = i[2];
                break;
            case spv::Op::OpConstant:
            case spv::Op::OpConstantTrue:
            case spv::Op::OpConstantFalse:
            case spv::Op::OpConstantNull:
            case spv::Op::OpLoad:
            case spv::Op::OpAccessChain:
            case spv::Op::OpInBoundsAccessChain:
            case spv::Op::OpCompositeExtract:
                gives = i[2];
                break;
            default:
                gives = IsFollowed(i.op) ? i[2] : 0;
                break;
        }

        if (gives >= this->m_definedAt.size()) {
            shortInstruction = true;
            return false;
        }

        if (gives != 0) {
            this->m_definedAt[gives] = at;
        }

        return true;
    });

    if (!whole || shortInstruction) {
        return Refuse(reason, "the translated program is not whole");
    }

    std::ranges::sort(this->m_numberTypes);
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> counts;
    this->decisions.all = static_cast<uint32_t>(deciding.size());

    for (const size_t word : deciding) {
        Decision decision;
        this->TakeKnown(word, decision, 0);
        this->decisions.byFields += decision.fields.empty() ? 0 : 1;

        for (const auto& field : decision.fields) {
            counts[field]++;
        }
    }

    for (const auto& [field, count] : counts) {
        this->decisions.fields.push_back({ { field.first, field.second }, count });
    }

    std::ranges::sort(this->uses, {}, &Use::word);
    return true;
}

} // namespace

bool FindDecisions(std::span<const uint32_t> module, uint32_t set, uint32_t binding, Decisions& decisions, std::string* reason) {
    Reader read(module, set, binding, std::nullopt);
    decisions = {};

    if (!read.Read(reason)) {
        return false;
    }

    decisions = std::move(read.decisions);
    return true;
}

bool OfferFields(std::vector<uint32_t>& module, uint32_t set, uint32_t binding, std::span<const FieldOffer> offers, uint32_t& offered, std::string* reason) {
    offered = 0;

    if (offers.size() > MOST_OFFERS) {
        return Refuse(reason, "more fields than can be offered");
    }

    Reader read(module, set, binding, offers);

    if (!read.Read(reason)) {
        return false;
    }

    if (read.uses.empty()) {
        return true;
    }

    if (read.boolType == 0 || read.firstDecoration == 0 || read.firstFunction == 0) {
        return Refuse(reason, "the translated program is not whole");
    }

    /// What a pipeline may give for a field.
    struct Given {
        uint32_t type = 0;
        uint32_t known = 0;
        uint32_t value = 0;
    };

    /// What stands for the read of a field in front of the decisions.
    struct Chosen {
        const Given* given = nullptr;
        uint32_t id = 0;
    };

    uint32_t nextId = module[BOUND_WORD];
    std::array<Given, MOST_OFFERS> given;
    // By the word after the read, and the read.
    std::map<std::pair<size_t, uint32_t>, Chosen> chosen;
    std::map<uint32_t, uint32_t> chosenOf;

    for (const Use& use : read.uses) {
        if (chosenOf.contains(use.id)) {
            continue;
        }

        const FieldPlace place = *read.FieldOf(use.id);
        const size_t i = static_cast<size_t>(std::ranges::find(offers, place, &FieldOffer::place) - offers.begin());

        if (given[i].known == 0) {
            given[i] = { read.TypeOf(use.id), nextId, nextId + 1 };
            nextId += 2;
            offered |= 1u << i;
        }

        const size_t at = read.DefinedAt(use.id);
        chosenOf[use.id] = nextId;
        chosen[{ at + (module[at] >> 16), use.id }] = { &given[i], nextId++ };
    }

    std::vector<uint32_t> changed(module.begin(), module.begin() + HEADER_WORDS);
    changed.reserve(module.size() + 256);
    size_t next = HEADER_WORDS;
    auto put = chosen.begin();
    auto use = read.uses.begin();

    ForEachInstruction(module, [&](const Instruction& i) {
        const size_t at = next;
        next += i.Count();

        for (size_t offer = 0; offer < offers.size(); offer++) {
            if (given[offer].known == 0) {
                continue;
            }

            if (at == read.firstDecoration) {
                Emit(changed, spv::Op::OpDecorate, { given[offer].known, Word(spv::Decoration::SpecId), offers[offer].knownConstant });
                Emit(changed, spv::Op::OpDecorate, { given[offer].value, Word(spv::Decoration::SpecId), offers[offer].valueConstant });
            } else if (at == read.firstFunction) {
                Emit(changed, spv::Op::OpSpecConstantFalse, { read.boolType, given[offer].known });
                Emit(changed, spv::Op::OpSpecConstant, { given[offer].type, given[offer].value, 0 });
            }
        }

        for (; put != chosen.end() && put->first.first == at; put++) {
            const uint32_t type = read.TypeOf(put->first.second);
            const Given& field = *put->second.given;
            uint32_t value = field.value;

            // Read as another kind of number elsewhere.
            if (type != field.type) {
                value = nextId++;
                Emit(changed, spv::Op::OpBitcast, { type, value, field.value });
            }

            Emit(changed, spv::Op::OpSelect, { type, put->second.id, field.known, value, put->first.second });
        }

        const size_t start = changed.size();
        changed.insert(changed.end(), i.words.begin(), i.words.end());

        for (; use != read.uses.end() && use->word < next; use++) {
            changed[start + (use->word - at)] = chosenOf[use->id];
        }

        return true;
    });

    changed[BOUND_WORD] = nextId;
    module = std::move(changed);
    return true;
}

} // namespace ModernPrograms
