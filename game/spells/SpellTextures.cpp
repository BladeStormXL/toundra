#include "game/spells/SpellTextures.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/storm/storm.h"

std::shared_ptr<HTEXTURE__> SpellTextures::Open(uint32_t file, bool repeatsAcross) {
    const FileKey key(file);

    if (key.IsEmpty() || !SFile::FileExists(key)) {
        return nullptr;
    }

    CStatus status;
    const HTEXTURE texture = TextureCreate(key, CGxTexFlags(GxTex_LinearMipLinear, 1, repeatsAcross, 0, 0, 0, 1), &status, 0);
    return texture ? std::shared_ptr<HTEXTURE__>(texture, TextureClose) : nullptr;
}
