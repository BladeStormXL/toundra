// What the settings and the library itself decide in a program: the fields of its blocks that decide, those a pipeline may be given,
// and that a program does the same as ever while it is given none.

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <vector>
#include "engine/graphics/device/modern-programs/Building.h"
#include "engine/graphics/device/modern-programs/Container.h"
#include "engine/graphics/device/modern-programs/KnownFields.h"
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/modern-programs/ProgramList.h"
#include "engine/graphics/device/modern-programs/Scene.h"
#include "engine/graphics/device/modern-programs/SpirvFields.h"
#include "engine/graphics/device/modern-programs/SpirvModule.h"
#include "engine/graphics/device/modern-programs/Translate.h"
#include "tools/modern-programs-test/Blocks.h"
#include "tools/modern-programs-test/Test.h"

namespace ModernProgramsTest {

namespace {

namespace fs = std::filesystem;
using namespace ModernPrograms;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    return text;
}

uint32_t g_failures = 0;
std::map<std::string, uint32_t> g_printed;

/// A check that fails for many programs is printed for the first ones.
void Expect(bool right, const char* what, const std::string& of = {}) {
    if (right) {
        return;
    }

    g_failures++;

    if (g_printed[what]++ < 4) {
        printf("wrong: fields: %s%s%s\n", what, of.empty() ? "" : ": ", of.c_str());
    }
}

/// A program of the list, inflated.
struct Listed {
    std::string file;
    uint32_t entry = 0;
    Bytes program;
};

/// Each different pixel program that a function of the library names.
std::vector<Listed> PixelProgramsOf(const fs::path& folder) {
    std::set<std::string> names;

    for (const ContainerUse& use : ListContainers({})) {
        if (use.stage == Stage::Pixel) {
            names.insert(Lower(std::string(use.container)));
        }
    }

    std::vector<Listed> programs;
    std::error_code error;

    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder, error)) {
        const std::string name = Lower(entry.path().stem().string());
        const Bytes bytes = entry.path().extension() == ".bls" && names.contains(name) ? ReadFile(entry.path()) : Bytes();
        Container container;
        std::set<std::array<std::byte, 16>> seen;

        if (bytes.empty() || !container.Open(bytes, nullptr) || container.ProgramStage() != Stage::Pixel) {
            continue;
        }

        for (uint32_t i = 0; i < container.EntryCount(); i++) {
            Bytes program;

            TranslateOptions options;

            if (container.Present(i) && OptionsOf({}, { name, i, Stage::Pixel }, options) && seen.insert(container.Identity(i)).second && container.Program(i, program, nullptr)) {
                programs.push_back({ name, i, std::move(program) });
            }
        }
    }

    return programs;
}

/// Calls @p work with each number under @p count, on all threads.
template <typename Work>
void ForEach(size_t count, unsigned threads, Work&& work) {
    std::atomic<size_t> next = 0;
    std::vector<std::thread> pool;

    for (unsigned i = 0; i < threads; i++) {
        pool.emplace_back([&] {
            for (size_t taken = next++; taken < count; taken = next++) {
                work(taken);
            }
        });
    }

    for (std::thread& thread : pool) {
        thread.join();
    }
}

/// The files that offer fields: the check's own rule.
bool IsOffering(const std::string& container) {
    return container.starts_with("combiners") || container == "guild" || container == "guild_noborder" || container == "guild_opaque" || container == "illum" || container == "uber"
        || container == "terrain" || container == "terrainlow" || container == "dnsky" || container == "dnclouds" || container == "dnplanet";
}

/// Of the files that offer, the four families: how far the name of a file tells them.
const char* FamilyOf(const std::string& container) {
    return container == "uber" ? "buildings" : container.starts_with("terrain") ? "ground" : container.starts_with("dn") ? "sky" : "combiners";
}

constexpr uint32_t W(auto value) {
    return static_cast<uint32_t>(value);
}

/// The instructions of a module, or none when it is not whole.
std::vector<Spirv::Instruction> InstructionsOf(std::span<const uint32_t> module) {
    std::vector<Spirv::Instruction> instructions;
    const bool whole = Spirv::ForEachInstruction(module, [&](const Spirv::Instruction& i) {
        instructions.push_back(i);
        return true;
    });
    return whole ? instructions : std::vector<Spirv::Instruction>();
}

/// What a decision is made of, and what decides: the operations a choice may stand in front of.
bool MayTakeChoice(spv::Op op) {
    const uint32_t number = W(op);
    return op == spv::Op::OpBranchConditional || op == spv::Op::OpSwitch || op == spv::Op::OpSelect || op == spv::Op::OpBitcast || op == spv::Op::OpNot || op == spv::Op::OpSNegate
        || (number >= W(spv::Op::OpConvertFToU) && number <= W(spv::Op::OpConvertUToF)) || (number >= W(spv::Op::OpLogicalEqual) && number <= W(spv::Op::OpFUnordGreaterThanEqual))
        || op == spv::Op::OpIAdd || op == spv::Op::OpISub || op == spv::Op::OpIMul || (number >= W(spv::Op::OpShiftRightLogical) && number <= W(spv::Op::OpBitwiseAnd));
}

/**
 * Whether a module that offers fields is the plain one, instruction by instruction, but for the constants, for the choices "known ?
 * value : read", and for the decisions that take a choice instead of its own read.
 */
bool IsSameButForChoices(std::span<const uint32_t> plain, std::span<const uint32_t> offering) {
    const std::vector<Spirv::Instruction> before = InstructionsOf(plain);
    const std::vector<Spirv::Instruction> after = InstructionsOf(offering);

    if (before.empty() || after.empty()) {
        return false;
    }

    // What the steps after the offer number comes later by as much as the offer took.
    const uint32_t moved = offering[Spirv::BOUND_WORD] - plain[Spirv::BOUND_WORD];
    std::map<uint32_t, uint32_t> fieldOfKnown;
    std::map<uint32_t, uint32_t> fieldOfValue;
    std::map<uint32_t, uint32_t> readOfChoice;
    std::set<uint32_t> taken;
    size_t next = 0;

    for (const Spirv::Instruction& i : after) {
        if (i.op == spv::Op::OpDecorate && i[2] == W(spv::Decoration::SpecId)) {
            const uint32_t number = i[3] - FIRST_FIELD_CONSTANT;
            (number % 2 == 0 ? fieldOfKnown : fieldOfValue)[i[1]] = number / 2;
            continue;
        }

        if ((i.op == spv::Op::OpSpecConstantFalse && fieldOfKnown.contains(i[2])) || (i.op == spv::Op::OpSpecConstant && fieldOfValue.contains(i[2]))) {
            continue;
        }

        if (i.op == spv::Op::OpBitcast && fieldOfValue.contains(i[3])) {
            fieldOfValue[i[2]] = fieldOfValue[i[3]];
            continue;
        }

        if (i.op == spv::Op::OpSelect && fieldOfKnown.contains(i[3])) {
            if (!fieldOfValue.contains(i[4]) || fieldOfValue[i[4]] != fieldOfKnown[i[3]]) {
                return false;
            }

            readOfChoice[i[2]] = i[5];
            continue;
        }

        if (next == before.size() || before[next].op != i.op || before[next].Count() != i.Count()) {
            return false;
        }

        const Spirv::Instruction& own = before[next++];

        for (size_t word = 1; word < i.Count(); word++) {
            if (i[word] == own[word] || i[word] == own[word] + moved) {
                continue;
            }

            const auto choice = readOfChoice.find(i[word]);

            if (choice == readOfChoice.end() || choice->second != own[word] || !MayTakeChoice(i.op)) {
                return false;
            }

            taken.insert(i[word]);
        }
    }

    return next == before.size() && taken.size() == readOfChoice.size() && fieldOfKnown.size() == OfferedFieldsOf(offering).Count();
}

/// What a program does with the constants it is given, read from its words.
class Words {
    public:
    explicit Words(const std::vector<Spirv::Instruction>& instructions) {
        for (const Spirv::Instruction& i : instructions) {
            switch (i.op) {
                case spv::Op::OpDecorate:
                    if (i[2] == W(spv::Decoration::SpecId)) {
                        this->m_numbers[i[1]] = i[3];
                    } else if (i[2] == W(spv::Decoration::DescriptorSet)) {
                        this->m_sets[i[1]] = i[3];
                    } else if (i[2] == W(spv::Decoration::Binding)) {
                        this->m_bindings[i[1]] = i[3];
                    }

                    break;
                case spv::Op::OpTypeFloat:
                    this->m_floats.insert(i[1]);
                    break;
                case spv::Op::OpConstant:
                case spv::Op::OpSpecConstant:
                case spv::Op::OpSpecConstantFalse:
                case spv::Op::OpBitcast:
                case spv::Op::OpLoad:
                case spv::Op::OpAccessChain:
                case spv::Op::OpInBoundsAccessChain:
                case spv::Op::OpCompositeExtract:
                case spv::Op::OpSelect:
                    this->m_made.emplace(i[2], i);
                    break;
                default:
                    break;
            }
        }
    }

    /// Whether every choice "known ? value : read" has the two constants of one field of KnownFields, reads the register and the byte
    /// of that field, and takes it for the kind of number it is.
    bool AreChoicesRight() const {
        return std::ranges::all_of(this->m_made, [&](const auto& one) {
            const Spirv::Instruction& i = one.second;
            const auto known = this->m_numbers.find(i[3]);

            if (i.op != spv::Op::OpSelect || known == this->m_numbers.end()) {
                return true;
            }

            const auto fields = KnownFields();
            const auto field = std::ranges::find(fields, known->second, &KnownField::knownConstant);
            const auto value = this->m_numbers.find(this->Origin(i[4]));
            return field != fields.end() && value != this->m_numbers.end() && value->second == field->valueConstant && this->IsReadOf(i[5], *field)
                && this->m_floats.contains(i[1]) == (field->type == FieldType::Float);
        });
    }

    private:
    Spirv::Instruction Made(uint32_t id) const {
        const auto made = this->m_made.find(id);
        return made != this->m_made.end() ? made->second : Spirv::Instruction{ spv::Op::OpNop, {} };
    }

    /// The id whose bits an id has.
    uint32_t Origin(uint32_t id) const {
        while (this->Made(id).op == spv::Op::OpBitcast) {
            id = this->Made(id)[3];
        }

        return id;
    }

    bool IsConstant(uint32_t id, uint32_t value) const {
        const Spirv::Instruction i = this->Made(id);
        return i.op == spv::Op::OpConstant && i.Count() == 4 && i[3] == value;
    }

    /// Whether an id is the number at the place of a field: read alone, or taken from its row.
    bool IsReadOf(uint32_t id, const KnownField& field) const {
        Spirv::Instruction read = this->Made(this->Origin(id));
        const uint32_t column = field.byteOffset / 4 % 4;
        const bool ofRow = read.op == spv::Op::OpCompositeExtract;

        if (ofRow) {
            if (read.Count() != 5 || read[4] != column) {
                return false;
            }

            read = this->Made(read[3]);
        }

        // In the block: its one member, the row, the number of the row.
        const Spirv::Instruction inBlock = this->Made(read[3]);

        if (read.op != spv::Op::OpLoad || inBlock.Count() != (ofRow ? 6u : 7u) || !this->IsConstant(inBlock[4], 0) || !this->IsConstant(inBlock[5], field.byteOffset / 16)
            || (!ofRow && !this->IsConstant(inBlock[6], column))) {
            return false;
        }

        // In the record: last comes the member that holds the address of the block.
        const Spirv::Instruction address = this->Made(this->Origin(inBlock[3]));
        const Spirv::Instruction inRecord = this->Made(address[3]);
        const auto set = this->m_sets.find(inRecord[3]);
        const auto binding = this->m_bindings.find(inRecord[3]);
        return address.op == spv::Op::OpLoad && inRecord.Count() > 4 && set != this->m_sets.end() && set->second == RECORDS_SET && binding != this->m_bindings.end()
            && binding->second == RECORDS_BINDING && this->IsConstant(inRecord.words.back(), field.blockRegister);
    }

    std::map<uint32_t, uint32_t> m_numbers;
    std::map<uint32_t, uint32_t> m_sets;
    std::map<uint32_t, uint32_t> m_bindings;
    std::set<uint32_t> m_floats;
    std::map<uint32_t, Spirv::Instruction> m_made;
};

/// A module with the values of its fields in place of the constants a pipeline would give.
std::vector<uint32_t> WithValues(std::span<const uint32_t> module, const GivenFields& given) {
    std::vector<uint32_t> changed(module.begin(), module.begin() + Spirv::HEADER_WORDS);
    std::map<uint32_t, uint32_t> numbers;

    Spirv::ForEachInstruction(module, [&](const Spirv::Instruction& i) {
        const size_t start = changed.size();

        if (i.op == spv::Op::OpDecorate && i[2] == W(spv::Decoration::SpecId)) {
            numbers[i[1]] = i[3];
            return true;
        }

        changed.insert(changed.end(), i.words.begin(), i.words.end());

        if (const auto number = numbers.find(i[2]); number != numbers.end() && (i.op == spv::Op::OpSpecConstantFalse || i.op == spv::Op::OpSpecConstant)) {
            const auto constants = std::span(given.constants).first(given.count);
            const auto constant = std::ranges::find(constants, number->second, &GivenConstant::number);

            if (constant != constants.end()) {
                const uint32_t value = given.data[constant->byteOffset / 4];
                const spv::Op op = i.op == spv::Op::OpSpecConstant ? spv::Op::OpConstant : value ? spv::Op::OpConstantTrue : spv::Op::OpConstantFalse;
                changed[start] = static_cast<uint32_t>(i.Count()) << 16 | W(op);

                if (i.op == spv::Op::OpSpecConstant) {
                    changed[start + 3] = value;
                }
            }
        }

        return true;
    });

    return changed;
}

/// How many branches and switches of a module the constants alone settle.
uint32_t SettledBranches(std::span<const uint32_t> module) {
    std::map<uint32_t, uint32_t> values;
    uint32_t settled = 0;

    Spirv::ForEachInstruction(module, [&](const Spirv::Instruction& i) {
        const auto valueOf = [&](uint32_t id) {
            const auto value = values.find(id);
            return value != values.end() ? std::optional(value->second) : std::nullopt;
        };
        const auto a = valueOf(i[3]);
        const auto b = valueOf(i[4]);
        const bool both = a && b;
        const float x = std::bit_cast<float>(a.value_or(0));
        const float y = std::bit_cast<float>(b.value_or(0));
        std::optional<uint32_t> gives;

        switch (i.op) {
            case spv::Op::OpBranchConditional:
            case spv::Op::OpSwitch:
                settled += values.contains(i[1]);
                break;
            case spv::Op::OpConstant:
                gives = i.Count() == 4 ? std::optional(i[3]) : std::nullopt;
                break;
            case spv::Op::OpConstantTrue:
                gives = 1;
                break;
            case spv::Op::OpConstantFalse:
                gives = 0;
                break;
            case spv::Op::OpBitcast:
                gives = a;
                break;
            case spv::Op::OpSelect:
                gives = a ? valueOf(*a ? i[4] : i[5]) : std::nullopt;
                break;
            case spv::Op::OpLogicalNot:
                gives = a ? std::optional<uint32_t>(!*a) : std::nullopt;
                break;
            case spv::Op::OpLogicalAnd:
                gives = a == 0u || b == 0u ? std::optional(0u) : both ? std::optional(1u) : std::nullopt;
                break;
            case spv::Op::OpLogicalOr:
                gives = a == 1u || b == 1u ? std::optional(1u) : both ? std::optional(0u) : std::nullopt;
                break;
            case spv::Op::OpIEqual:
                gives = both ? std::optional<uint32_t>(*a == *b) : std::nullopt;
                break;
            case spv::Op::OpINotEqual:
                gives = both ? std::optional<uint32_t>(*a != *b) : std::nullopt;
                break;
            case spv::Op::OpFOrdEqual:
                gives = both ? std::optional<uint32_t>(x == y) : std::nullopt;
                break;
            case spv::Op::OpFUnordNotEqual:
                gives = both ? std::optional<uint32_t>(x != y) : std::nullopt;
                break;
            case spv::Op::OpFOrdLessThan:
                gives = both ? std::optional<uint32_t>(x < y) : std::nullopt;
                break;
            case spv::Op::OpFOrdGreaterThan:
                gives = both ? std::optional<uint32_t>(x > y) : std::nullopt;
                break;
            default:
                break;
        }

        if (gives) {
            values[i[2]] = *gives;
        }

        return true;
    });

    return settled;
}

/// A module whose first branch hangs on the last of many operations in a row, each on truth values and taking the one before.
std::vector<uint32_t> WithChain(std::span<const uint32_t> module, spv::Op op, uint32_t links) {
    std::vector<uint32_t> changed(module.begin(), module.begin() + Spirv::HEADER_WORDS);
    uint32_t next = module[Spirv::BOUND_WORD];
    uint32_t boolType = 0;
    uint32_t condition = 0;
    size_t merge = 0;

    // The first branch, and where its merge stands before it.
    Spirv::ForEachInstruction(module, [&](const Spirv::Instruction& i) {
        const auto at = static_cast<size_t>(i.words.data() - module.data());
        boolType = i.op == spv::Op::OpTypeBool ? i[1] : boolType;
        merge = i.op == spv::Op::OpSelectionMerge ? at : merge;
        condition = i.op == spv::Op::OpBranchConditional ? i[1] : 0;
        return condition == 0;
    });

    changed.assign(module.begin(), module.begin() + merge);

    for (uint32_t link = 0; link < links; link++) {
        const uint32_t before = link == 0 ? condition : next - 1;

        if (op == spv::Op::OpSelect) {
            Spirv::Emit(changed, op, { boolType, next, before, before, before });
        } else {
            Spirv::Emit(changed, op, { boolType, next, before, before });
        }

        next++;
    }

    const size_t branch = changed.size() + (module[merge] >> 16);
    changed.insert(changed.end(), module.begin() + merge, module.end());
    changed[branch + 1] = next - 1;
    changed[Spirv::BOUND_WORD] = next;
    return changed;
}

/// The number of the field at a place, KNOWN_FIELDS for none.
uint32_t FieldAt(uint32_t blockRegister, uint32_t byteOffset) {
    const auto fields = KnownFields();
    return static_cast<uint32_t>(std::ranges::find_if(fields, [&](const KnownField& field) { return field.blockRegister == blockRegister && field.byteOffset == byteOffset; }) - fields.begin());
}

/// Some bytes of a block of the pixel stage.
struct Part {
    uint32_t blockRegister;
    uint32_t first;
    uint32_t end;
};

/// What the effects of the spells on a model fill, or may.
constexpr Part OF_SPELLS[] = {
    { 0, 84, 88 },
    { 0, 96, 100 },
    { 0, 112, 176 },
    { 0, 256, 320 },
    { 0, 424, 436 },
    { 2, 0, 65536 },
};

// Decisions of every kind the offer knows, and of those it leaves alone.
const char* const DECIDES = R"(
cbuffer Surface : register(b0) { float4 surface[28]; };
cbuffer Cells : register(b4) { uint4 cells[3]; };
cbuffer Scene : register(b5) { float4 scene[180]; };
cbuffer Light : register(b8) { float4 light[11]; };
cbuffer Shadows : register(b9) { float4 shadows[143]; };
Texture2D image : register(t0);
SamplerState how : register(s0);
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD1) : SV_Target {
    float4 colour = image.Sample(how, uv);
    [branch] if (scene[172].y > 0) { colour *= image.Sample(how, uv * 2); }
    // A part of the decision is of the pixel.
    [branch] if (cells[2].x != 0 && uv.x > 0.5) { colour += image.Sample(how, uv * 3); }
    // A whole number that a block of floats holds.
    [branch] switch (asuint(shadows[46].x)) { case 1: colour += image.Sample(how, uv * 4); break; case 2: colour *= image.Sample(how, uv * 5); break; default: break; }
    // Two fields that follow each other in the list, one of each kind.
    [branch] if (asuint(shadows[46].y) != 0) { colour += image.Sample(how, uv * 9); }
    [branch] if (shadows[142].x > 0) { colour += image.Sample(how, uv * 10); }
    // A sum of floats, a number of the pixel, and a field that a spell needs: none is offered.
    [branch] if (light[5].z + light[5].w > 1) { colour += image.Sample(how, uv * 6); }
    [branch] if (light[8].x > uv.y) { colour += image.Sample(how, uv * 7); }
    [branch] if (surface[7].w > 0) { colour += image.Sample(how, uv * 8); }
    // Read, and deciding nothing.
    return colour * scene[172].y * surface[5].x;
}
)";

} // namespace

uint32_t RunFieldChecks(const Validator& validator, const Compiler& compiler) {
    g_failures = 0;

    // The list of the fields: their order, their numbers, and what is never among them.
    const auto fields = KnownFields();

    for (uint32_t i = 0; i < KNOWN_FIELDS; i++) {
        const KnownField& field = fields[i];
        Expect(field.byteOffset % 4 == 0 && field.blockRegister < RECORD_BLOCK_ADDRESSES && FieldAt(field.blockRegister, field.byteOffset) == i, "a field is one number of a block, and none comes twice");
        Expect(field.knownConstant == FIRST_FIELD_CONSTANT + 2 * i && field.valueConstant == field.knownConstant + 1, "the constants of the fields follow each other");
        Expect(std::ranges::none_of(OF_SPELLS, [&](const Part& part) { return part.blockRegister == field.blockRegister && field.byteOffset + 4 > part.first && field.byteOffset < part.end; }), "what a spell fills is never offered");
    }

    // The option tells translations apart, and only then the revision of the list does.
    TranslateOptions plain;
    TranslateOptions offering;
    offering.offersFields = true;
    offering.buffersFirstBinding = 20;
    plain.buffersFirstBinding = 20;
    Expect(plain.Key() == (static_cast<uint32_t>(plain.form) | 19u << 16) && offering.Key() == (plain.Key() | 0x400u | KNOWN_FIELDS_REVISION << 11), "the option is in the key, and a key without it is the one of ever");

    // The values of the blocks this library fills.
    const SceneFrame frame = SomeFrame();
    std::array<std::vector<std::byte>, RECORD_BLOCK_ADDRESSES> memory;
    FilledBlocks blocks;
    const auto fill = [&](uint32_t blockRegister, size_t bytes, auto&& write) {
        memory[blockRegister].resize(bytes);
        Expect(write(std::span<std::byte>(memory[blockRegister])), "a block is filled");
        blocks[blockRegister] = memory[blockRegister];
    };

    BuildingShadows shadows;
    shadows.count = 3;
    fill(0, BUILDING_SURFACE_BYTES, [&](std::span<std::byte> to) { std::ranges::fill(to, std::byte{ 0x11 }); return true; });
    fill(4, LIGHT_CELLS_BYTES, [&](std::span<std::byte> to) { return FillLightCells({}, true, to); });
    fill(5, BUILDING_SCENE_BYTES, [&](std::span<std::byte> to) { return FillBuildingScene(frame, to); });
    fill(7, EXTRA_LIGHT_BYTES, [&](std::span<std::byte> to) { return FillExtraLight(frame, to); });
    fill(8, BUILDING_LIGHT_BYTES, [&](std::span<std::byte> to) { return FillBuildingLight(frame, {}, {}, to); });
    fill(9, SUN_SHADOWS_BYTES, [&](std::span<std::byte> to) { return FillSunShadows(frame, shadows, to); });

    const OfferedFields all = { (1u << KNOWN_FIELDS) - 1 };
    const uint32_t one = std::bit_cast<uint32_t>(1.0f);
    const std::array<uint32_t, KNOWN_FIELDS> wanted = { 0x11111111, 0x11111111, 1, frame.frame.light.linear ? one : 0, 0, 0, 0, 3, 0, one, 1, 0 };
    FieldValues values;
    const uint64_t asked = AllocationsAsked();
    Expect(TakeFieldValues(all, blocks, values) && values.words == wanted, "the values are those of the blocks, by their bits");
    const GivenFields given = GiveFieldValues(all, values);
    Expect(AllocationsAsked() == asked, "nothing is allocated");
    Expect(given.count == 2 * KNOWN_FIELDS && given.data[0] == 1, "every field is given by two constants");

    for (uint32_t i = 0; i < KNOWN_FIELDS; i++) {
        const GivenConstant& known = given.constants[2 * i];
        const GivenConstant& value = given.constants[2 * i + 1];
        Expect(known.number == fields[i].knownConstant && known.byteOffset == 0 && known.bytes == 4 && value.number == fields[i].valueConstant && value.bytes == 4 && given.data[value.byteOffset / 4] == wanted[i], "a field is given its value");
    }

    // Of some alone, the others count for nothing.
    const OfferedFields some = { 1u << 2 | 1u << 7 };
    FieldValues few;
    blocks[5] = {};
    Expect(TakeFieldValues(some, blocks, few) && few.words[2] == 1 && few.words[7] == 3 && std::ranges::count(few.words, 0u) == KNOWN_FIELDS - 2 && GiveFieldValues(some, few).count == 4, "a program takes the values of the fields it offers alone");
    Expect(!TakeFieldValues(all, blocks, values), "nothing is known of a draw without one of the blocks");
    blocks[9] = blocks[9].first(46 * 16);
    Expect(!TakeFieldValues(some, blocks, few), "nor with a block that ends before the field");
    Expect(few != values || few == FieldValues(), "values compare by their words");

    // Two zeros, and two patterns of no number: other bits are other values, and the same bits are the same.
    const OfferedFields lone = { 1u << 5 };
    std::vector<FieldValues> met;

    for (const uint32_t pattern : { 0x00000000u, 0x80000000u, 0x7FC00000u, 0x7FC00001u }) {
        FieldValues once;
        FieldValues again;
        std::memcpy(memory[8].data() + fields[5].byteOffset, &pattern, sizeof(pattern));
        Expect(TakeFieldValues(lone, blocks, once) && TakeFieldValues(lone, blocks, again) && once == again && once.words[5] == pattern, "the same bits are the same value");
        Expect(std::ranges::find(met, once) == met.end(), "a zero with its sign and each pattern of no number are values of their own");
        met.push_back(once);
    }

    // A program of a few lines.
    Bytes program;
    std::string message;
    Translation usual;

    if (!compiler.Compile(DECIDES, "ps_6_0", program, message)) {
        Expect(false, "the program of the decisions compiles", message);
        return g_failures;
    }

    const uint32_t offered = 1u << FieldAt(5, 172 * 16 + 4) | 1u << FieldAt(4, 32) | 1u << FieldAt(9, 46 * 16) | 1u << FieldAt(9, 46 * 16 + 4) | 1u << FieldAt(9, 142 * 16);

    for (const RecordForm form : { RecordForm::Single, RecordForm::Numbered, RecordForm::NumberedByDraw }) {
        TranslateOptions options;
        options.form = form;
        Translation offers;
        Expect(Translate(program, options, usual, &message) && usual.fields == OfferedFields() && OfferedFieldsOf(usual.spirv) == OfferedFields(), "without the option nothing is offered", message);
        options.offersFields = true;
        Expect(Translate(program, options, offers, &message), "a program that offers fields translates", message);
        Expect(offers.fields.bits == offered, "what is offered: the fields that decide alone, or with others through \"and\"", std::to_string(offers.fields.bits));
        Expect(OfferedFieldsOf(offers.spirv) == offers.fields, "the words say what is offered");
        Expect(validator.Available() && validator.Validate(offers.spirv, message), "a program that offers fields is valid", message);
        Expect(IsSameButForChoices(usual.spirv, offers.spirv), "given nothing, a program that offers fields does what it does without");
        Expect(Words(InstructionsOf(offers.spirv)).AreChoicesRight(), "each choice stands for the field its constants are of");
        Expect(RecordNumberOf(offers.spirv) == RecordNumberOf(usual.spirv) && offers.readsRecords == usual.readsRecords, "a program that offers fields has its record from the same place");
    }

    // Words that are cut short, and more offers than there may be.
    std::vector<uint32_t> cut(usual.spirv.begin(), usual.spirv.begin() + Spirv::HEADER_WORDS + 1);
    const std::vector<uint32_t> before = cut;
    uint32_t bits = 0;
    const FieldOffer offer = { { 5, 172 * 16 + 4 }, 64, 65 };
    Expect(!OfferFields(cut, RECORDS_SET, RECORDS_BINDING, { &offer, 1 }, bits, &message) && cut == before && bits == 0, "a module that is not whole is refused and left as it is");
    const std::vector<FieldOffer> many(MOST_OFFERS + 1, offer);
    Expect(!OfferFields(usual.spirv, RECORDS_SET, RECORDS_BINDING, many, bits, &message), "more fields than can be offered are refused");

    // Decisions further from their fields than is followed: the field is left out, however long the way, and nothing else is.
    const uint32_t LINKS = 20000;
    std::vector<FieldOffer> offers;

    for (const KnownField& field : fields) {
        offers.push_back({ { field.blockRegister, field.byteOffset }, field.knownConstant, field.valueConstant });
    }

    Translation single;
    Expect(Translate(program, { RecordForm::Single }, single, &message), "a program translates", message);
    std::vector<uint32_t> longWay = WithChain(single.spirv, spv::Op::OpLogicalAnd, LINKS);
    Expect(OfferFields(longWay, RECORDS_SET, RECORDS_BINDING, offers, bits, &message) && bits == (offered & ~(1u << FieldAt(5, 172 * 16 + 4))), "a field that is too far from its decision is left out", message);
    Expect(validator.Validate(longWay, message), "a program with a long way to a decision is valid", message);
    std::vector<uint32_t> manyDecisions = WithChain(single.spirv, spv::Op::OpSelect, LINKS);
    Expect(OfferFields(manyDecisions, RECORDS_SET, RECORDS_BINDING, offers, bits, &message) && bits == offered, "a field near one decision of many is offered", message);
    Expect(validator.Validate(manyDecisions, message), "a program with many decisions in a row is valid", message);

    // Decisions and reads without what they take.
    for (const spv::Op op : { spv::Op::OpSelect, spv::Op::OpBranchConditional, spv::Op::OpSwitch, spv::Op::OpCompositeExtract }) {
        std::vector<uint32_t> bare = single.spirv;
        Spirv::Emit(bare, op, {});
        const std::vector<uint32_t> own = bare;
        Expect(!OfferFields(bare, RECORDS_SET, RECORDS_BINDING, offers, bits, &message) && bare == own && bits == 0, "an instruction without its operands is refused", std::to_string(W(op)));
    }

    return g_failures;
}

uint32_t RunFieldFolderChecks(const fs::path& folder, const std::string& validatorDll, unsigned threads) {
    g_failures = 0;

    struct Family {
        uint32_t programs = 0;
        uint32_t offering = 0;
        uint32_t fields = 0;
        uint32_t most = 0;
        uint64_t plainBytes = 0;
        uint64_t bytes = 0;
        /// The branches and switches that values settle, and how many are there.
        uint32_t settled = 0;
        uint32_t branches = 0;
        std::array<uint32_t, KNOWN_FIELDS> byField = {};
    };

    std::vector<Listed> programs = PixelProgramsOf(folder);
    std::erase_if(programs, [](const Listed& program) { return !IsOffering(program.file); });
    Expect(!programs.empty(), "the folder has the files that offer fields");

    const ListChoices choices = { RecordForm::NumberedByDraw, false, 22, PixelNumbers::Pushed, true };
    // A day in the open: no lamp, three maps of the sun, and what never changes.
    FieldValues ofDay;
    ofDay.words[7] = 3;
    ofDay.words[9] = std::bit_cast<uint32_t>(1.0f);
    ofDay.words[10] = 1;

    std::mutex mutex;
    std::map<std::string, Family> families;

    // One validator for each thread.
    std::atomic<size_t> next = 0;
    ForEach(threads, threads, [&](size_t) {
        const Validator validator(validatorDll);

        for (size_t i = next++; i < programs.size(); i = next++) {
            const Listed& program = programs[i];
            const std::string of = program.file + " " + std::to_string(program.entry);
            TranslateOptions options;
            OptionsOf(choices, { program.file, program.entry, Stage::Pixel }, CallRecords::One, options);
            TranslateOptions without = options;
            without.offersFields = false;
            Translation plain;
            Translation offers;
            std::string message;
            const bool translated = Translate(program.program, options, offers, &message) && Translate(program.program, without, plain, nullptr);
            const bool valid = translated && validator.Available() && validator.Validate(offers.spirv, message);
            const bool same = translated && (offers.fields.bits == 0 ? offers.spirv == plain.spirv : IsSameButForChoices(plain.spirv, offers.spirv));

            const bool right = translated && Words(InstructionsOf(offers.spirv)).AreChoicesRight();

            // The values in place, as a driver has them.
            const std::vector<uint32_t> withValues = translated ? WithValues(offers.spirv, GiveFieldValues(offers.fields, ofDay)) : std::vector<uint32_t>();
            std::string valuesMessage;
            const bool validWithValues = translated && validator.Available() && validator.Validate(withValues, valuesMessage);
            const uint32_t settledBefore = translated ? SettledBranches(offers.spirv) : 0;
            const uint32_t settled = translated ? SettledBranches(withValues) : 0;
            const std::vector<Spirv::Instruction> instructions = InstructionsOf(withValues);

            const std::lock_guard lock(mutex);
            Expect(right, "each choice stands for the field its constants are of", of);
            Expect(validWithValues && OfferedFieldsOf(withValues) == OfferedFields(), "a program is valid with the values of its fields in place", of + ": " + valuesMessage);
            Expect(settledBefore == 0, "nothing is settled without values", of);
            Expect(options.offersFields, "the programs of these files offer fields", of);
            Expect(translated, "a program that offers fields translates", of + ": " + message);
            Expect(valid, "a program that offers fields is valid", of + ": " + message);
            Expect(same, "given nothing, a program that offers fields does what it does without", of);
            Expect(OfferedFieldsOf(offers.spirv) == offers.fields, "the words say what is offered", of);

            Family& family = families[FamilyOf(program.file)];
            family.programs++;
            family.settled += settled;
            family.branches += static_cast<uint32_t>(std::ranges::count_if(instructions, [](const Spirv::Instruction& i) { return i.op == spv::Op::OpBranchConditional || i.op == spv::Op::OpSwitch; }));
            family.offering += offers.fields.bits != 0;
            family.fields += offers.fields.Count();
            family.most = std::max(family.most, offers.fields.Count());
            family.plainBytes += plain.spirv.size() * sizeof(uint32_t);
            family.bytes += offers.spirv.size() * sizeof(uint32_t);

            for (uint32_t field = 0; field < KNOWN_FIELDS; field++) {
                family.byField[field] += offers.fields.bits >> field & 1;
            }
        }
    });

    for (const auto& [name, family] : families) {
        printf("fields: %s: %u programs, %u offer some, %.1f each, %u at most; %llu bytes, %llu without (+%.2f %%); by field:", name.c_str(), family.programs, family.offering,
            static_cast<double>(family.fields) / std::max(family.programs, 1u), family.most, static_cast<unsigned long long>(family.bytes), static_cast<unsigned long long>(family.plainBytes),
            100.0 * static_cast<double>(family.bytes - family.plainBytes) / static_cast<double>(std::max<uint64_t>(family.plainBytes, 1)));

        for (const uint32_t count : family.byField) {
            printf(" %u", count);
        }

        printf("; %u branches of %u are settled by the values of a day\n", family.settled, family.branches);
        Expect(family.settled != 0 || family.branches == 0, "values settle branches", name);
    }

    return g_failures;
}

uint32_t PrintDecidingFields(const fs::path& folder, unsigned threads) {
    struct Tally {
        uint32_t programs = 0;
        uint32_t decisions = 0;
    };

    struct FileTally {
        Tally all;
        uint32_t byFields = 0;
        std::map<std::pair<uint32_t, uint32_t>, Tally> fields;
    };

    const std::vector<Listed> programs = PixelProgramsOf(folder);
    std::vector<Decisions> decisions(programs.size());
    std::atomic<uint32_t> failed = 0;
    std::atomic<uint32_t> refused = 0;

    ForEach(programs.size(), threads, [&](size_t i) {
        TranslateOptions options;
        options.form = RecordForm::Single;
        Translation translation;
        const bool translated = Translate(programs[i].program, options, translation, nullptr);
        refused += !translated;
        failed += translated && !FindDecisions(translation.spirv, RECORDS_SET, RECORDS_BINDING, decisions[i], nullptr);
    });

    std::map<std::string, FileTally> files;

    for (size_t i = 0; i < programs.size(); i++) {
        FileTally& file = files[programs[i].file];
        file.all.programs++;
        file.all.decisions += decisions[i].all;
        file.byFields += decisions[i].byFields;

        for (const DecidingField& field : decisions[i].fields) {
            Tally& tally = file.fields[{ field.place.blockRegister, field.place.byteOffset }];
            tally.programs++;
            tally.decisions += field.decisions;
        }
    }

    for (const auto& [name, file] : files) {
        printf("%s: %u programs, %u decisions, %u by fields\n", name.c_str(), file.all.programs, file.all.decisions, file.byFields);

        for (const auto& [place, tally] : file.fields) {
            printf("    b%u row %u.%c: %u programs, %u decisions%s\n", place.first, place.second / 16, "xyzw"[place.second / 4 % 4], tally.programs, tally.decisions,
                IsOffering(name) && FieldAt(place.first, place.second) != KNOWN_FIELDS ? ", offered" : "");
        }
    }

    printf("%u programs are refused, %u are not whole\n", refused.load(), failed.load());
    return programs.empty() ? 1 : failed.load();
}

} // namespace ModernProgramsTest
