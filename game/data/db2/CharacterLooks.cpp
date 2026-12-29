#include "game/data/db2/CharacterLooks.h"
#include <algorithm>
#include <cctype>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/IConsole.h"
#include "engine/models/M2Shared.h"
#include "game/data/Tables.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/db2/CreatureRows.h"
#include "game/data/db2/RowLists.h"
#include "game/data/records/ChrRacesRec.h"

// See CharacterLooks.h.

namespace {

/// The folder the 3.3.5 files have the bodies of the characters in, as PathKey writes it.
constexpr std::string_view BODIES = "character\\";
/// The group of the meshes of the glow of the eyes.
constexpr uint32_t EYE_GLOW = 17;
constexpr uint32_t GROUP_SIZE = 100;

using RowLists::List;
using RowLists::Of;
using RowLists::RowsBy;

/// The choices of each option and the options of each model, in the order the game offers them.
std::unordered_map<uint32_t, std::vector<const CharacterChoiceRow*>> s_choicesByOption;
std::unordered_map<uint32_t, std::vector<const CharacterOptionRow*>> s_optionsByModel;
/// Every mesh the options of a model can show, sorted.
std::unordered_map<uint32_t, std::vector<uint32_t>> s_meshesByModel;
/// The file of the colours of each material that was asked for; 0 when it is not there.
std::unordered_map<uint32_t, uint32_t> s_foundByMaterial;
RowsBy s_elementsByChoice;
RowsBy s_layersByLayout;
RowsBy s_requiredByRequirement;
RowsBy s_conversionsByRace;
/// The choices of the creatures made like characters: the number of the row of the creature, then the choice.
RowsBy s_creatureChoicesByExtra;
RowsBy s_helmetsById;
/// The file of the colours of a material.
RowsBy s_fileByMaterial;
std::unordered_map<uint32_t, CharacterLayout> s_layouts;
/// The looks the 3.3.5 file of races names, with the row of the newer file that shows the same character. Sorted.
std::vector<std::pair<uint32_t, const CreatureDisplayRow*>> s_raceDisplays;
/// The model of the file of a newer body, by its number: several rows may name one file.
std::unordered_map<uint32_t, const CharacterModelRow*> s_modelByFile;
/// The same for the bodies asked for by a path that leads to one of these files, as PathKey writes it.
std::unordered_map<std::string, const CharacterModelRow*> s_modelByPath;
/// The numbers of the models that have a choice of another body.
std::vector<uint32_t> s_modelsWithBodies;

/// A race and a sex as one number.
uint32_t Pair(uint32_t raceId, uint32_t sexId) {
    return raceId << 8 | (sexId & 0xFF);
}

/// A path in small letters and without its extension.
std::string PathKey(std::string_view path) {
    const size_t dot = path.rfind('.');
    const size_t cut = path.find_last_of("\\/");
    std::string key(dot == std::string_view::npos || (cut != std::string_view::npos && dot < cut) ? path : path.substr(0, dot));

    for (char& letter : key) {
        letter = letter == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
    }

    return key;
}

/// Notes the file of a newer body. False: another row had it.
bool AddBody(const CreatureModelRow& body, const CharacterModelRow& model) {
    const bool isNew = s_modelByFile.emplace(body.file, &model).second;

    if (const char* name = SFile::Identify(body.File()).name) {
        s_modelByPath.emplace(PathKey(name), &model);
    }

    return isNew;
}

/// A file to compare with others: its size, and how it starts once that is asked. The start of a model has the counts and the places of
/// all it is made of.
class ComparedFile {
    public:
    explicit ComparedFile(FileKey key) {
        if (SFile::OpenEx(nullptr, key, 0, &this->m_file)) {
            this->m_size = SFileGetFileSize(this->m_file, nullptr);
        }
    }

    ComparedFile(ComparedFile&& other) noexcept : m_file(std::exchange(other.m_file, nullptr)), m_size(other.m_size), m_start(std::move(other.m_start)) {}
    ComparedFile& operator=(ComparedFile&&) = delete;

    ~ComparedFile() {
        if (this->m_file) {
            SFileCloseFile(this->m_file);
        }
    }

    /** Two files that are not there are not the same. */
    bool IsSame(ComparedFile& other) {
        return this->m_size && this->m_size == other.m_size && !this->Start().empty() && this->Start() == other.Start();
    }

    private:
    const std::string& Start() {
        if (this->m_file && this->m_start.empty()) {
            this->m_start.resize(std::min<size_t>(this->m_size, 0x4000));

            if (!SFileReadFile(this->m_file, this->m_start.data(), static_cast<uint32_t>(this->m_start.size()), nullptr, nullptr, 0)) {
                this->m_start.clear();
            }

            SFileCloseFile(std::exchange(this->m_file, nullptr));
        }

        return this->m_start;
    }

    SFileImpl* m_file = nullptr;
    uint32_t m_size = 0;
    std::string m_start;
};

/// The 3.3.5 file may name a newer body, and the data may have one at the path of the 3.3.5 model of the race too: whoever asks for that one
/// is given the newer body all the same.
void FindCopies() {
    std::vector<std::pair<ComparedFile, const CharacterModelRow*>> bodies;
    std::unordered_set<std::string> asked;

    for (const auto& [file, model] : s_modelByFile) {
        bodies.emplace_back(ComparedFile(FileKey(file)), model);
    }

    for (const CreatureModelRow& row : g_table<CreatureModelRow>.StockRows()) {
        const std::string path = PathKey(row.modelName);

        if (bodies.empty() || !path.starts_with(BODIES) || s_modelByPath.contains(path) || !asked.insert(path).second) {
            continue;
        }

        ComparedFile stock{ FileKey(path + ".m2") };
        const auto same = std::ranges::find_if(bodies, [&stock](auto& body) { return stock.IsSame(body.first); });

        if (same != bodies.end()) {
            s_modelByPath.emplace(path, same->second);
        }
    }
}

/// The file of the colours of a material, or 0 when it is not there.
uint32_t MaterialFile(uint32_t material) {
    const auto [known, isNew] = s_foundByMaterial.try_emplace(material);

    if (isNew) {
        for (const auto& [key, file] : Of(s_fileByMaterial, material)) {
            if (file && SFile::FileExists(FileKey(file))) {
                known->second = file;
                break;
            }
        }
    }

    return known->second;
}

CharacterBlend BlendOf(uint32_t mode) {
    switch (mode) {
        case 0:
        case 1:
            return CharacterBlend::Copy;
        case 4:
            return CharacterBlend::Multiply;
        case 6:
            return CharacterBlend::Overlay;
        case 7:
            return CharacterBlend::Screen;
        case 9:
            return CharacterBlend::AlphaAdd;
        default:
            return CharacterBlend::Alpha;
    }
}

/// The choice of each option of a model, in the order of the options.
struct Taken {
    const CharacterOptionRow* option;
    const CharacterChoiceRow* choice;
};

bool Holds(const std::vector<Taken>& taken, uint32_t choiceId) {
    return std::any_of(taken.begin(), taken.end(), [choiceId](const Taken& one) { return one.choice && one.choice->id == choiceId; });
}

int32_t ClassBit(uint32_t classId) {
    // Of what nothing names, a character without a class takes what a warrior may.
    const uint32_t bit = (classId ? classId : 1) - 1;
    return bit < 32 ? static_cast<int32_t>(1u << bit) : 0;
}

/**
 * Whether a character may have a choice.
 *
 * @param named    its numbers or its list name the choice: without a class, it says something of the class it has
 */
bool IsAllowed(const CharacterChoiceRow& choice, uint32_t classId, const std::vector<Taken>& taken, bool named = false) {
    const CharacterRequirementRow* asked = choice.requirementId ? g_table<CharacterRequirementRow>.Find(choice.requirementId) : nullptr;

    if (!asked) {
        return true;
    }

    if ((classId || !named) && asked->classMask != 0 && asked->classMask != -1 && !(asked->classMask & ClassBit(classId))) {
        return false;
    }

    const auto required = Of(s_requiredByRequirement, asked->id);

    return required.empty() || std::any_of(required.begin(), required.end(), [&](const std::pair<uint32_t, uint32_t>& row) { return Holds(taken, g_table<CharacterRequiredChoiceRow>.Rows()[row.second].choiceId); });
}

/// Whether a player may take a choice at all.
bool IsForPlayers(const CharacterChoiceRow& choice) {
    const CharacterRequirementRow* asked = choice.requirementId ? g_table<CharacterRequirementRow>.Find(choice.requirementId) : nullptr;
    return !asked || (asked->type & CharacterRequirementRow::TYPE::PLAYER);
}

const CharacterGeosetRow* GeosetOf(const CharacterElementRow& element) {
    return element.geosetId ? g_table<CharacterGeosetRow>.Find(element.geosetId) : nullptr;
}

bool ShowsEyeGlow(const CharacterChoiceRow& choice) {
    for (const auto& [key, row] : Of(s_elementsByChoice, choice.id)) {
        const CharacterGeosetRow* geoset = GeosetOf(g_table<CharacterElementRow>.Rows()[row]);

        if (geoset && geoset->group == EYE_GLOW) {
            return true;
        }
    }

    return false;
}

template <class Row, class Key>
void ListInOrder(const Formats::Table<Row>& table, std::unordered_map<uint32_t, std::vector<const Row*>>& lists, Key key) {
    lists.clear();

    for (const Row& row : table.Rows()) {
        lists[key(row)].push_back(&row);
    }

    for (auto& [id, list] : lists) {
        std::sort(list.begin(), list.end(), [](const Row* a, const Row* b) { return a->order != b->order ? a->order < b->order : a->id < b->id; });
    }
}

/// The list of a number, empty when it has none.
template <class Value>
std::span<const Value> ListOf(const std::unordered_map<uint32_t, std::vector<Value>>& lists, uint32_t id) {
    const auto list = lists.find(id);
    return list == lists.end() ? std::span<const Value>() : std::span<const Value>(list->second);
}

/// The choices of an option, in the order the game offers them.
std::span<const CharacterChoiceRow* const> ChoicesOf(const CharacterOptionRow& option) {
    return ListOf(s_choicesByOption, option.id);
}

/// Every option of the model, without a choice.
std::vector<Taken> OptionsOf(const CharacterModelRow& model) {
    std::vector<Taken> taken;

    for (const CharacterOptionRow* option : ListOf(s_optionsByModel, model.id)) {
        taken.push_back({ option, nullptr });
    }

    return taken;
}

/// Lists the meshes the options of each model can show.
void ListMeshes() {
    s_meshesByModel.clear();

    for (const auto& [model, options] : s_optionsByModel) {
        std::vector<uint32_t>& meshes = s_meshesByModel[model];

        for (const CharacterOptionRow* option : options) {
            for (const CharacterChoiceRow* choice : ChoicesOf(*option)) {
                for (const auto& [key, row] : Of(s_elementsByChoice, choice->id)) {
                    if (const CharacterGeosetRow* geoset = GeosetOf(g_table<CharacterElementRow>.Rows()[row])) {
                        meshes.push_back(geoset->group * GROUP_SIZE + geoset->mesh);
                    }
                }
            }
        }

        std::sort(meshes.begin(), meshes.end());
        meshes.erase(std::unique(meshes.begin(), meshes.end()), meshes.end());
    }
}

/// Gives a choice to its option, when the option is one of the model.
bool Take(std::vector<Taken>& taken, uint32_t choiceId) {
    const CharacterChoiceRow* choice = g_table<CharacterChoiceRow>.Find(choiceId);

    if (!choice) {
        return false;
    }

    for (Taken& one : taken) {
        if (one.option->id == choice->optionId) {
            one.choice = choice;
            return true;
        }
    }

    return false;
}

/// Whether the character has what a choice needs: of each option of its model the choice asks something of, one of the
/// choices asked for.
bool HasNeeded(const CharacterChoiceRow& choice, const std::vector<Taken>& taken) {
    const auto required = Of(s_requiredByRequirement, choice.requirementId);

    return !choice.requirementId || std::all_of(taken.begin(), taken.end(), [&required](const Taken& one) {
        bool asks = false;

        for (const auto& [key, row] : required) {
            const CharacterChoiceRow* needed = g_table<CharacterChoiceRow>.Find(g_table<CharacterRequiredChoiceRow>.Rows()[row].choiceId);

            if (needed && needed->optionId == one.option->id) {
                if (needed == one.choice) {
                    return true;
                }

                asks = true;
            }
        }

        return !asks;
    });
}

/// No entry of the choices that were given.
constexpr size_t NOT_GIVEN = static_cast<size_t>(-1);

/// The choices that were given, over those of the options they are of.
struct Given {
    std::span<const GivenChoice> choices;
    /// As many as `choices`.
    std::vector<ChoiceFate> fates;
    /// The entry each option has its choice from.
    std::vector<size_t> entries;
    /// What each option had before.
    std::vector<const CharacterChoiceRow*> before;

    Given(std::span<const GivenChoice> choices, std::vector<Taken>& taken) : choices(choices), fates(choices.size(), ChoiceFate::Kept), entries(taken.size(), NOT_GIVEN), before(taken.size()) {
        for (size_t entry = 0; entry < choices.size(); entry++) {
            const CharacterChoiceRow* choice = g_table<CharacterChoiceRow>.Find(choices[entry].choice);

            if (!choice || (choices[entry].option && choices[entry].option != choice->optionId)) {
                this->fates[entry] = choice ? ChoiceFate::OptionMismatch : ChoiceFate::UnknownChoice;
                continue;
            }

            const auto one = std::find_if(taken.begin(), taken.end(), [choice](const Taken& each) { return each.option->id == choice->optionId; });

            if (one == taken.end()) {
                this->fates[entry] = ChoiceFate::OtherModel;
                continue;
            }

            const size_t option = static_cast<size_t>(one - taken.begin());

            if (this->entries[option] != NOT_GIVEN) {
                this->fates[this->entries[option]] = ChoiceFate::DuplicateOption;
            } else {
                this->before[option] = one->choice;
            }

            this->entries[option] = entry;
            one->choice = choice;
        }
    }
};

/// Gives the options that have no choice, or one the character may not have, the first one it may.
void Settle(std::vector<Taken>& taken, uint32_t classId, Given* given = nullptr) {
    // A choice may ask for that of an option after it: the second round sees them all. What was given is asked what it
    // needs once every option has a choice, and one more round follows what is taken away.
    const int32_t rounds = given && !given->choices.empty() ? 3 : 2;
    // What the numbers of the character name: under what was given, what the option had before.
    std::vector<const CharacterChoiceRow*> named;

    for (size_t option = 0; option < taken.size(); option++) {
        named.push_back(given && given->entries[option] != NOT_GIVEN ? given->before[option] : taken[option].choice);
    }

    for (int32_t round = 0; round < rounds; round++) {
        for (Taken& one : taken) {
            const size_t option = static_cast<size_t>(&one - taken.data());

            if (given && given->entries[option] != NOT_GIVEN) {
                if (round == 0 || HasNeeded(*one.choice, taken)) {
                    continue;
                }

                given->fates[given->entries[option]] = ChoiceFate::NeedsChoice;
                given->entries[option] = NOT_GIVEN;
                one.choice = given->before[option];
            }

            if (one.choice && IsAllowed(*one.choice, classId, taken, one.choice == named[option])) {
                continue;
            }

            one.choice = nullptr;

            for (const CharacterChoiceRow* choice : ChoicesOf(*one.option)) {
                if (IsForPlayers(*choice) && IsAllowed(*choice, classId, taken)) {
                    one.choice = choice;
                    break;
                }
            }
        }
    }
}

/// Whether the tables have all a character of this model is made from: a damaged or missing file leaves its race to the
/// 3.3.5 model, and not to a model without a skin.
bool CanBeChosen(const CharacterModelRow& model) {
    const auto layout = s_layouts.find(model.layoutId);
    return layout != s_layouts.end() && !layout->second.rectangles.empty() && !ListOf(s_optionsByModel, model.id).empty() && !Of(s_layersByLayout, model.layoutId).empty() && !s_choicesByOption.empty() && !s_elementsByChoice.empty() && !s_fileByMaterial.empty() && !g_table<CharacterGeosetRow>.Rows().empty() && !g_table<CharacterMaterialRow>.Rows().empty();
}

/// The meshes and the textures of the choices.
CharacterLook LookOf(const CharacterModelRow& model, const std::vector<Taken>& taken) {
    CharacterLook look;
    look.model = &model;
    const auto layout = s_layouts.find(model.layoutId);
    look.layout = layout == s_layouts.end() ? nullptr : &layout->second;
    look.governed = ListOf(s_meshesByModel, model.id);

    // The texture laid on each target.
    std::unordered_map<uint32_t, uint32_t> materials;

    for (const Taken& one : taken) {
        if (!one.choice) {
            continue;
        }

        look.choices.push_back(one.choice->id);

        for (const auto& [key, row] : Of(s_elementsByChoice, one.choice->id)) {
            const CharacterElementRow& element = g_table<CharacterElementRow>.Rows()[row];

            if (element.relatedChoiceId && !Holds(taken, element.relatedChoiceId)) {
                continue;
            }

            if (const CharacterGeosetRow* geoset = GeosetOf(element)) {
                look.geosets.push_back(geoset->group * GROUP_SIZE + geoset->mesh);
            }

            if (const CharacterMaterialRow* material = element.materialId ? g_table<CharacterMaterialRow>.Find(element.materialId) : nullptr) {
                materials[material->target] = material->material;
            }

            if (const CharacterBoneSetRow* boneSet = element.boneSetId ? g_table<CharacterBoneSetRow>.Find(element.boneSetId) : nullptr) {
                look.parts.boneSets.push_back(boneSet->file);
            }

            if (const CharacterSkinnedModelRow* skinned = element.skinnedModelId ? g_table<CharacterSkinnedModelRow>.Find(element.skinnedModelId) : nullptr) {
                std::vector<CharacterExtraModel>& models = look.parts.models;
                auto extra = std::find_if(models.begin(), models.end(), [skinned](const CharacterExtraModel& one) { return one.file == skinned->file && one.textures.empty(); });

                if (extra == models.end()) {
                    models.push_back({ skinned->file, {}, {} });
                    extra = models.end() - 1;
                }

                extra->geosets.push_back(skinned->group * GROUP_SIZE + skinned->mesh);
            }

            if (const CharacterItemGeosetRow* item = element.itemGeosetId ? g_table<CharacterItemGeosetRow>.Find(element.itemGeosetId) : nullptr) {
                look.itemGeosets.push_back(item);
            }
        }
    }

    std::vector<const CharacterLayerRow*> layers;

    for (const auto& [key, row] : Of(s_layersByLayout, model.layoutId)) {
        layers.push_back(&g_table<CharacterLayerRow>.Rows()[row]);
    }

    std::stable_sort(layers.begin(), layers.end(), [](const CharacterLayerRow* a, const CharacterLayerRow* b) { return a->layer < b->layer; });

    for (const CharacterLayerRow* layer : layers) {
        const auto material = materials.find(layer->targets[0]);
        const uint32_t file = material == materials.end() ? 0 : MaterialFile(material->second);

        if (!file) {
            continue;
        }

        auto texture = std::find_if(look.textures.begin(), look.textures.end(), [layer](const CharacterTexture& one) { return one.type == layer->textureType; });

        if (texture == look.textures.end()) {
            look.textures.push_back({ layer->textureType, {} });
            texture = look.textures.end() - 1;
        }

        texture->layers.push_back({ file, layer->targets[0], layer->sections, BlendOf(layer->blendMode) });
    }

    return look;
}

/// Keeps the choices of the creatures, each creature's in the order of the file. The table has those of the whole newer game, and goes
/// after that.
void ListCreatureChoices() {
    s_creatureChoicesByExtra.clear();
    s_creatureChoicesByExtra.reserve(g_table<CreatureChoiceRow>.Rows().size());

    for (const CreatureChoiceRow& row : g_table<CreatureChoiceRow>.Rows()) {
        s_creatureChoicesByExtra.emplace_back(row.extraId, row.choiceId);
    }

    std::ranges::stable_sort(s_creatureChoicesByExtra, {}, &std::pair<uint32_t, uint32_t>::first);
    g_table<CreatureChoiceRow>.Clear();
}

} // namespace

void CharacterLooks::Load() {
    ListInOrder(g_table<CharacterChoiceRow>, s_choicesByOption, [](const CharacterChoiceRow& row) { return row.optionId; });
    ListInOrder(g_table<CharacterOptionRow>, s_optionsByModel, [](const CharacterOptionRow& row) { return row.modelId; });
    List(g_table<CharacterElementRow>, s_elementsByChoice, [](const CharacterElementRow& row) { return row.choiceId; });
    ListMeshes();
    List(g_table<CharacterLayerRow>, s_layersByLayout, [](const CharacterLayerRow& row) { return row.layoutId; });
    List(g_table<CharacterRequiredChoiceRow>, s_requiredByRequirement, [](const CharacterRequiredChoiceRow& row) { return row.requirementId; });
    List(g_table<CharacterConversionRow>, s_conversionsByRace, [](const CharacterConversionRow& row) { return Pair(row.raceId, row.sexId); });
    ListCreatureChoices();
    List(g_table<HelmetGeosetRow>, s_helmetsById, [](const HelmetGeosetRow& row) { return row.helmetId; });
    s_layouts.clear();
    s_modelByFile.clear();
    s_modelByPath.clear();
    s_fileByMaterial.clear();
    s_foundByMaterial.clear();
    s_raceDisplays.clear();

    s_fileByMaterial.reserve(g_table<TextureFileRow>.Rows().size());

    for (const TextureFileRow& row : g_table<TextureFileRow>.Rows()) {
        if (row.usage == TextureFileRow::USAGE::COLOR) {
            s_fileByMaterial.emplace_back(row.material, row.id);
        }
    }

    // The list says all of them that is asked.
    g_table<TextureFileRow>.Clear();

    std::sort(s_fileByMaterial.begin(), s_fileByMaterial.end());

    // A skin larger than this is a damaged row: the largest of the game is 2048 pixels wide.
    constexpr uint32_t LARGEST = 4096;

    for (const CharacterLayoutRow& row : g_table<CharacterLayoutRow>.Rows()) {
        const auto isSide = [](uint32_t side) { return side >= 64 && side <= LARGEST && !(side & (side - 1)); };

        if (isSide(row.width) && isSide(row.height)) {
            CharacterLayout& layout = s_layouts[row.id];
            layout.width = row.width;
            layout.height = row.height;
        }
    }

    for (const CharacterRectangleRow& row : g_table<CharacterRectangleRow>.Rows()) {
        const auto layout = s_layouts.find(row.layoutId);

        if (layout == s_layouts.end() || row.section >= 31 || row.x < 0 || row.y < 0 || row.width <= 0 || row.height <= 0) {
            continue;
        }

        const int64_t right = static_cast<int64_t>(row.x) + row.width, bottom = static_cast<int64_t>(row.y) + row.height;

        if (right <= layout->second.width && bottom <= layout->second.height) {
            layout->second.rectangles.push_back({ row.section, row.x, row.y, row.width, row.height });
        }
    }

    for (const ChrRacesRec& race : g_table<ChrRacesRec>.Rows()) {
        for (uint32_t sex = 0; sex < 2; sex++) {
            const CharacterModelRow* model = Find(race.m_ID, sex);
            const CreatureDisplayRow* display = model && CanBeChosen(*model) ? g_table<CreatureDisplayRow>.FindNewer(model->displayId) : nullptr;

            if (display) {
                s_raceDisplays.emplace_back(static_cast<uint32_t>(sex ? race.m_FemaleDisplayId : race.m_MaleDisplayId), display);
            }
        }
    }

    std::sort(s_raceDisplays.begin(), s_raceDisplays.end());
}

void CharacterLooks::FinishModels() {
    uint32_t models = 0;

    for (const CharacterModelRow& row : g_table<CharacterModelRow>.Rows()) {
        const CreatureDisplayRow* display = g_table<CreatureDisplayRow>.FindNewer(row.displayId);
        const CreatureModelRow* model = display ? CreatureLooks::ModelOf(*display) : nullptr;

        if (model && CreatureLooks::IsNewer(*model)) {
            models += AddBody(*model, row) ? 1 : 0;
        } else {
            ConsoleWriteA("Characters: the model %u has no file that can be opened: its race keeps its 3.3.5 model", WARNING_COLOR, row.id);
        }
    }

    if (models) {
        ConsoleWriteA("Characters: %u models and %u choices are read from the newer files", DEFAULT_COLOR, models, static_cast<uint32_t>(g_table<CharacterChoiceRow>.Rows().size()));
    }

    // The other bodies are characters of the same model.
    s_modelsWithBodies.clear();

    for (const CharacterElementRow& element : g_table<CharacterElementRow>.Rows()) {
        const CharacterBodyRow* other = element.bodyId ? g_table<CharacterBodyRow>.Find(element.bodyId) : nullptr;
        const CreatureModelRow* body = other ? CreatureLooks::FindModel(static_cast<int32_t>(other->modelId)) : nullptr;
        const CharacterChoiceRow* choice = body && CreatureLooks::IsNewer(*body) ? g_table<CharacterChoiceRow>.Find(element.choiceId) : nullptr;
        const CharacterOptionRow* option = choice ? g_table<CharacterOptionRow>.Find(choice->optionId) : nullptr;
        const CharacterModelRow* model = option ? g_table<CharacterModelRow>.Find(option->modelId) : nullptr;

        if (model) {
            AddBody(*body, *model);
            s_modelsWithBodies.push_back(model->id);
        }
    }

    FindCopies();
}

const CharacterModelRow* CharacterLooks::Find(uint32_t raceId, uint32_t sexId) {
    // Who has a sex the game does not know has no model: the sex is an index for its helmet and its voice.
    if (sexId > 1) {
        return nullptr;
    }

    for (const CharacterRaceModelRow& row : g_table<CharacterRaceModelRow>.Rows()) {
        if (row.raceId == raceId && row.sexId == sexId) {
            return g_table<CharacterModelRow>.Find(row.modelId);
        }
    }

    return nullptr;
}

uint32_t CharacterLooks::RaceOf(const CharacterModelRow& model) {
    uint32_t race = 0;

    for (const CharacterRaceModelRow& row : g_table<CharacterRaceModelRow>.Rows()) {
        if (row.modelId == model.id && (!race || row.raceId < race)) {
            race = row.raceId;
        }
    }

    return race;
}

const CreatureDisplayRow* CharacterLooks::DisplayOfRace(uint32_t displayId) {
    const auto found = std::lower_bound(s_raceDisplays.begin(), s_raceDisplays.end(), displayId, [](const std::pair<uint32_t, const CreatureDisplayRow*>& one, uint32_t id) { return one.first < id; });
    return found != s_raceDisplays.end() && found->first == displayId ? found->second : nullptr;
}

uint32_t CharacterLooks::StockDisplayOf(const CharacterModelRow& model) {
    for (const auto& [displayId, display] : s_raceDisplays) {
        if (display->id == model.displayId) {
            return displayId;
        }
    }

    return 0;
}

const CharacterModelRow* CharacterLooks::OfBody(const CreatureModelRow* body) {
    if (!body) {
        return nullptr;
    }

    if (body->file) {
        const auto found = s_modelByFile.find(body->file);
        return found == s_modelByFile.end() ? nullptr : found->second;
    }

    const auto found = s_modelByPath.empty() ? s_modelByPath.end() : s_modelByPath.find(PathKey(body->modelName));
    return found == s_modelByPath.end() ? nullptr : found->second;
}

bool CharacterLooks::IsBody(const CM2Shared& model) {
    return s_modelByFile.contains(model.m_fileNumber) || (!s_modelByPath.empty() && s_modelByPath.contains(PathKey(model.m_fileName)));
}

namespace {

/// The choices of a character: what it was given, then what its five numbers, its class and the order of the choices
/// say.
std::vector<Taken> Decide(const CharacterModelRow& model, const CharacterValues& values, std::span<const GivenChoice> choices, std::span<ChoiceFate> fates) {
    std::vector<Taken> taken = OptionsOf(model);
    const uint32_t numbers[CharacterConversionRow::VALUE::VALUES] = { 0, values.skin, values.face, values.hairStyle, values.hairColor, values.facialHair };
    const auto conversions = Of(s_conversionsByRace, Pair(values.raceId, values.sexId));

    // A row that holds for two values together wins over one that holds for its own alone.
    for (const bool withOther : { false, true }) {
        for (const auto& [key, at] : conversions) {
            const CharacterConversionRow& row = g_table<CharacterConversionRow>.Rows()[at];

            if ((row.otherValue != 0) != withOther || row.value == 0 || row.value >= CharacterConversionRow::VALUE::VALUES || row.number != numbers[row.value]) {
                continue;
            }

            if (!withOther || (row.otherValue < CharacterConversionRow::VALUE::VALUES && row.otherNumber == numbers[row.otherValue])) {
                Take(taken, row.choiceId);
            }
        }
    }

    // The eyes of a class that has its own: those only that class may have, and that glow.
    for (Taken& one : taken) {
        for (const CharacterChoiceRow* choice : ChoicesOf(*one.option)) {
            const CharacterRequirementRow* asked = choice->requirementId ? g_table<CharacterRequirementRow>.Find(choice->requirementId) : nullptr;

            if (asked && values.classId && asked->classMask == ClassBit(values.classId) && ShowsEyeGlow(*choice)) {
                one.choice = choice;
                break;
            }
        }
    }

    Given given(choices, taken);
    Settle(taken, values.classId, &given);
    std::copy_n(given.fates.begin(), std::min(fates.size(), given.fates.size()), fates.begin());
    return taken;
}

} // namespace

bool CharacterLooks::HasChoices() {
    return !g_table<CharacterChoiceRow>.Rows().empty();
}

uint32_t CharacterLooks::OptionOf(uint32_t choiceId) {
    const CharacterChoiceRow* choice = g_table<CharacterChoiceRow>.Find(choiceId);
    return choice ? choice->optionId : 0;
}

CharacterLook CharacterLooks::Choose(const CharacterModelRow& model, const CharacterValues& values, std::span<const GivenChoice> given) {
    return LookOf(model, Decide(model, values, given, {}));
}

std::vector<GivenChoice> CharacterLooks::Judge(const CharacterModelRow& model, const CharacterValues& values, std::span<const GivenChoice> given, std::span<ChoiceFate> fates) {
    std::vector<GivenChoice> choices;

    for (const Taken& one : Decide(model, values, given, fates)) {
        if (one.choice) {
            choices.push_back({ one.option->id, one.choice->id });
        }
    }

    return choices;
}

const CreatureModelRow* CharacterLooks::BodyOf(const CharacterModelRow& model, const CharacterValues& values, std::span<const GivenChoice> given) {
    if (std::find(s_modelsWithBodies.begin(), s_modelsWithBodies.end(), model.id) != s_modelsWithBodies.end()) {
        const std::vector<Taken> taken = Decide(model, values, given, {});

        for (const Taken& one : taken) {
            for (const auto& [key, row] : Of(s_elementsByChoice, one.choice ? one.choice->id : 0)) {
                const CharacterElementRow& element = g_table<CharacterElementRow>.Rows()[row];
                const CharacterBodyRow* other = element.bodyId && (!element.relatedChoiceId || Holds(taken, element.relatedChoiceId)) ? g_table<CharacterBodyRow>.Find(element.bodyId) : nullptr;
                const CreatureModelRow* body = other ? CreatureLooks::FindModel(static_cast<int32_t>(other->modelId)) : nullptr;

                if (body && CreatureLooks::IsNewer(*body) && !CreatureLooks::IsNotDrawn(*body)) {
                    return body;
                }
            }
        }
    }

    const CreatureDisplayRow* display = g_table<CreatureDisplayRow>.FindNewer(model.displayId);
    const CreatureModelRow* body = display ? CreatureLooks::ModelOf(*display) : nullptr;
    return body && !CreatureLooks::IsNotDrawn(*body) ? body : nullptr;
}

bool CharacterLooks::HasOwnChoices(const CreatureExtraRow& extra) {
    return !Of(s_creatureChoicesByExtra, extra.id).empty();
}

bool CharacterLooks::CanDress(const CreatureExtraRow& extra, const CreatureModelRow* body) {
    // One of the newer file is a row only with a model for them.
    return CreatureLooks::IsNewer(extra) || (g_table<ChrRacesRec>.Find(extra.raceId) && extra.sexId < 2) || (OfBody(body) && Find(extra.raceId, extra.sexId));
}

CharacterLook CharacterLooks::ChooseCreature(const CharacterModelRow& model, const CreatureExtraRow& extra) {
    std::vector<Taken> taken = OptionsOf(model);

    // What the row of a creature says is what it looks like, whatever a player would need for it.
    for (const auto& [key, choice] : Of(s_creatureChoicesByExtra, extra.id)) {
        Take(taken, choice);
    }

    std::vector<Taken> settled = taken;
    Settle(settled, extra.classId);

    for (size_t option = 0; option < taken.size(); option++) {
        if (!taken[option].choice) {
            taken[option].choice = settled[option].choice;
        }
    }

    return LookOf(model, taken);
}

uint32_t CharacterLooks::BakedSkin(const CreatureExtraRow& extra) {
    for (const uint32_t material : { extra.bakeMaterialHD, extra.bakeMaterial }) {
        if (const uint32_t file = material ? MaterialFile(material) : 0) {
            return file;
        }
    }

    return 0;
}

std::span<const std::pair<uint32_t, uint32_t>> CharacterLooks::FilesOfMaterial(uint32_t material) {
    return Of(s_fileByMaterial, material);
}

bool CharacterLooks::HelmetHides(uint32_t helmetId, uint32_t raceId, uint32_t group, bool& known) {
    const auto rows = Of(s_helmetsById, helmetId);
    known = helmetId && !rows.empty();

    return known && std::any_of(rows.begin(), rows.end(), [&](const std::pair<uint32_t, uint32_t>& at) {
        const HelmetGeosetRow& row = g_table<HelmetGeosetRow>.Rows()[at.second];
        return row.raceId == raceId && row.group == group;
    });
}
