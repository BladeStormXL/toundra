#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <windows.h>
#include "engine/memory/CDataAllocator.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "game/entities/appearance/CharacterOutfit.h"
#include "game/entities/objects/WGUID.h"

class CCharacterComponent;
class Unit;
class CreatureStats_C;
class CM2Model;
class CSimpleFrame;
struct lua_State;

/// The clothes an extension gives a frame, for the models it shows of one display.
struct ModelOutfit {
    uint32_t displayId = 0;
    CharacterOutfit outfit;
};

class CGCharacterModelBase : public CSimpleModel {
    public:
    static CDataAllocator s_characterModelBaseHeap;
    static int32_t s_metatable;
    static int32_t s_objectType;
    static const char* s_objectTypeName;

    static void operator delete(void* ptr);
    static CSimpleFrame* Create(CSimpleFrame* parent);
    static void CreateScriptMetaTable();
    static void DestroyScriptMetaTable();
    static int32_t GetObjectType();
    static void RegisterScriptMethods(lua_State* L);

    WOWGUID m_unitGuid;
    uint32_t m_sequenceSet;
    uint32_t m_sequenceResetTime;
    const CreatureStats_C* m_creatureStats;
    /// What dresses the model. Null for a model nobody dresses here: that of a unit in a frame that is no dressing room, a creature.
    CCharacterComponent* m_component;

    private:
    /// The display an extension asked for: made again each time the frame is shown, in place of a unit or a creature. 0: none.
    uint32_t m_displayId;
    /// The display the present model was made of; 0 for the model of a unit or of a file, and without a model.
    uint32_t m_shownDisplayId;
    std::unique_ptr<const ModelOutfit> m_outfit;

    public:
    ~CGCharacterModelBase() override;
    int32_t GetScriptMetaTable() override;
    bool IsA(int32_t type) override;
    bool IsA(const char* typeName) override;
    const char* GetObjectTypeName() override;
    int32_t HideThis() override;
    int32_t ShowThis() override;
    BOOL IsDrawable() override;
    void UpdateModel() override;
    void SetModel(CM2Model* model) override;
    void OnModelLoaded(CM2Model* model) override;
    /**
     * As for any model, but that the newer model of a character has its cameras in the order of the 3.3.5 one, which is what the
     * interface counts on: the face, then the body. The newer files have them either way round.
     */
    void SetCameraByIndex(uint32_t index) override;
    virtual CM2Model* GetDuplicateUnitCharacterModel(Unit unit);

    CGCharacterModelBase(CSimpleFrame* parent);
    void RefreshUnit(WOWGUID guid);
    void SetUpModel(Unit unit);
    void SetUpModel(const CreatureStats_C* stats);
    void SetCreature(const CreatureStats_C* stats);
    void RotateModel(float facing);
    /** Shows a creature display from now on, at once or when the frame is next shown. 0: the frame is empty. */
    void SetDisplay(uint32_t displayId);
    /** Empties the frame until it is shown again, and forgets the display an extension asked for. */
    void ClearModel();
    /** The clothes of the models of one display, a creature of that display included, but never of a unit. Null: none. Worn at once. */
    void SetOutfit(std::unique_ptr<const ModelOutfit> outfit);
    /** Makes the model again in the clothes it came in. False, and nothing is done, when no extension has a say in what it is. */
    bool WearAgain();
    /** Forgets the display and the clothes: who gave them goes. */
    void ForgetGiven();

    protected:
    void ConfigureCamera();

    private:
    /** Whether a unit was asked for last. One that is out of range leaves the former model in place, and nothing dresses it any more. */
    bool HasUnit() const;
    bool WearsOutfit() const;
    void ShowDisplay(uint32_t displayId);
    void DressDisplay();
};
