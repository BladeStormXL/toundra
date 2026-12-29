#pragma once

#include <cstddef>
#include <cstdint>
#include <windows.h>
#include "engine/base/Handle.h"
#include "engine/base/Status.h"
#include "engine/core/files/FileKey.h"
#include "engine/graphics/images/Types.h"
#include "engine/graphics/textures/TextureLevels.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/graphics/device/Types.h"
#include "engine/services/Types.h"
#include "engine/storm/stpl.h"
#include "engine/math/CImVector.h"

namespace Casc {

enum class Priority : uint8_t;

}

class CTexture;
class C2Vector;
class CTextureAtlas;
class CTextureBlobTexture;
class CTgaFile;

enum TEXFILETYPE {
    TEXFILE_UNKNOWN = 0,
    TEXFILE_TGA = 1,
    TEXFILE_BLP = 2,
    TEXFILETYPE_UNKNOWN = 0,
    TEXFILETYPE_TGA = 1,
    TEXFILETYPE_BLP = 2,
    NUM_TEXFILETYPES = 3,
};

class CGxTexCache {
    public:
    CGxTex* gxTex;
    uint32_t time;
    uint32_t size;
    TSLink<CGxTexCache> link;

    CGxTexCache();
    ~CGxTexCache();
};

class HASHKEY_TEXTUREFILE {
    public:
    char* m_filename;
    /// The number of a texture that was asked for by one: a name of digits alone is another file.
    uint32_t m_number;
    CGxTexFlags m_texFlags;
    uint32_t m_anyTexFlags : 1;

    HASHKEY_TEXTUREFILE();
    bool operator==(const HASHKEY_TEXTUREFILE& key) const;
};

class CTexture : public CHandleObject, public TSHashObject<CTexture, HASHKEY_TEXTUREFILE> {
    public:
    enum FLAGS : int32_t {
        NONE = 0,
        IS_OPAQUE = 1,
        UNKNOWN_2 = 2,
        USE_ATLAS = 4,
        STREAMING_ASYNC = 0x20,
        /// Its file cannot be read, and it is of one colour.
        IS_UNREADABLE = 0x40,
    };

    uint16_t flags;
    uint8_t bestMip;
    uint8_t alphaBits;
    CStatus status;
    CAsyncObject* asyncObject;
    /// The number of the request for its file, in the order they came.
    uint32_t asyncOrder;
    CGxTex* m_gxTex;
    EGxTexTarget gxTexTarget;
    uint16_t gxWidth;
    uint16_t gxHeight;
    EGxTexFormat gxTexFormat;
    EGxTexFormat dataFormat;
    CGxTexFlags gxTexFlags;
    CTextureAtlas* atlas;
    int32_t atlasBlockIndex;
    TextureLevels levels;
    TSLink<CTexture> link;
    /// Without its extension; the digits of `number` for one that was asked for by its number.
    char filename[260];
    /// 0 for one that was asked for by its name.
    uint32_t number;
    /// Which file it came from, whatever it was asked by (SFileImpl::m_number); 0 when that is not known.
    uint32_t fileNumber;

    ~CTexture() override;
    const char* GetObjectName() override;

    CTexture();
};

class CTextureAtlas {
    public:
    static CTextureAtlas* Alloc(uint32_t width, uint32_t height, EGxTexFormat format, EGxTexFormat dataFormat, CGxTexFlags flags);
    static void Free(CTextureAtlas* atlas, CTexture* texture);
    static CTextureAtlas* Get(CTexture* texture);

    uint16_t m_refCount;
    uint16_t m_dirty;
    uint32_t m_width;
    uint32_t m_height;
    uint32_t m_capacity;
    uint32_t m_used;
    uint32_t m_freeSlot;
    CGxTex* m_gxTex;
    EGxTexFormat m_format;
    CGxTexFlags m_texFlags;
    EGxTexFormat m_dataFormat;
    uint32_t m_slots;
    CTexture* m_textures[64];
    int32_t m_updateSlot;
    TSLink<CTextureAtlas> m_link;

    CTextureAtlas();
    ~CTextureAtlas();
    void Reload();
    void Update(CTexture* texture);
};

void AsyncTextureDestroyedCallback(CAsyncObject* object);
void AsyncTextureFailureCallback(CTexture* texture);
void AsyncTextureHandler();
void AsyncTextureProcess(CAsyncObject* object, BOOL immediate);
int32_t AsyncTextureStatus();
void AsyncTextureSuccessCallback(CTexture* texture);
bool AsyncTextureWait(CTexture* texture);
/** Both take the file, open: a TGA too when it is asked for by its number. @param name the file without its extension, or its number */
CTexture* CreateBlpAsync(SFileImpl* file, FileKey name, uint32_t flags, CGxTexFlags texFlags);
CTexture* CreateBlpSync(SFileImpl* file, FileKey name, uint32_t flags, CGxTexFlags texFlags);
/** @param extension where the name has its own, or could; null when there is nothing to complete */
HTEXTURE CreateBlpTexture(FileKey fileKey, char* extension, uint32_t flags, CGxTexFlags texFlags);
HTEXTURE CreateTgaTexture(const char* fileName, char* extension, int32_t flags, CGxTexFlags texFlags, CStatus* status);
void FillInSolidTexture(const CImVector& color, CTexture* texture);
MipBits* GetDefaultTexture(EGxTexTarget target, uint32_t width, uint32_t height);
/** Closes the file. @param fileName for the log */
int32_t LoadBlpMips(SFileImpl* file, const char* fileName, MipBits** images, uint32_t* width, uint32_t* height, int32_t* opaque, uint32_t* alphaBits, PIXEL_FORMAT* pixelFormat);
int32_t LoadBlpWithAlias(const CTexture* texture, MipBits** images);
uint32_t LoadPredrawnMips(CTgaFile* image, const char* format, int32_t flags, MipBits* images);
/** Closes the file. @param fileName the start of the names of its levels, when they are files of their own; null for none */
int32_t LoadTgaMips(SFileImpl* file, const char* fileName, int32_t flags, MipBits** images, uint32_t* width, uint32_t* height, EGxTexFormat* gxTexFormat, int32_t* opaque, uint32_t* alphaBits, PIXEL_FORMAT* pixelFormat);
char* OsPathFindExtensionWithDot(const char* path);
int32_t PumpBlpTextureAsync(CTexture* texture, void* data, uint32_t bytes);
void GxTexNullUserFunc(EGxTexCommand command, uint32_t width, uint32_t height, uint32_t face, uint32_t level, void* userArg, uint32_t& texelStrideInBytes, const void*& texels);
void RequestImageDimensions(uint32_t* width, uint32_t* height, uint32_t* bestMip);
void ResolveMipLevel(EGxTexCommand command, uint32_t width, uint32_t height, uint32_t face, uint32_t level, void* userArg, uint32_t& texelStrideInBytes, const void*& texels);
MipBits* TextureAllocMippedImg(PIXEL_FORMAT format, uint32_t width, uint32_t height);
CGxTex* TextureAllocGxTex(EGxTexTarget target, uint32_t width, uint32_t height, uint32_t depth, EGxTexFormat format, CGxTexFlags flags, void* userArg, GxTexUserFunc userFunc, EGxTexFormat dataFormat, const char* name);
int32_t TextureBuildAliasPath(char* buffer, const char* fileName);
HTEXTURE TextureCacheGetTexture(char* fileName, char* extension, CGxTexFlags texFlags);
HTEXTURE TextureCacheGetTexture(const CImVector& color);
void TextureCacheUpdate();
void TextureCacheNewTexture(HTEXTURE texture);
void TextureCacheNewTexture(HTEXTURE texture, CGxTexFlags texFlags);
void TextureCacheNewTexture(HTEXTURE texture, const CImVector& color);
uint32_t TextureCacheGetMaxSize();
HTEXTURE TextureCacheGetTexture(const char* fileName);
uint32_t TextureCalcGxTexSize(EGxTexFormat format, uint32_t width, uint32_t height, EGxTexFilter filter);
int32_t TextureCalcMipCount(uint32_t width, uint32_t height);
int32_t TextureCanUpdate(HTEXTURE texture);
/** Gives back a texture that was asked for or duplicated: the last one to do so frees it. */
void TextureClose(HTEXTURE texture);
void TextureComputeLoadProgress(HTEXTURE texture, int64_t& loaded, int64_t& total);
/** One texture stands for a file, whether it is asked for by its name or by its number, as far as the storage knows both. */
HTEXTURE TextureCreate(FileKey file, CGxTexFlags texFlags, CStatus* status, uint32_t flags);
HTEXTURE TextureCreate(EGxTexTarget target, uint32_t width, uint32_t height, uint32_t depth, EGxTexFormat format, EGxTexFormat dataFormat, CGxTexFlags texFlags, void* userArg, GxTexUserFunc userFunc, const char* name, int32_t defaultFilter);
HTEXTURE TextureCreate(uint32_t width, uint32_t height, EGxTexFormat format, EGxTexFormat dataFormat, CGxTexFlags texFlags, void* userArg, GxTexUserFunc userFunc, const char* name, int32_t defaultFilter);
HTEXTURE TextureCreateBlob(char* fileName, CGxTexFlags texFlags, CStatus* status, int32_t defaultFilter);
SFileImpl* TextureCreateOpenFile(FileKey fileKey, int32_t flags);
HTEXTURE TextureCreateSolid(const CImVector& color);
void TextureDestroy();
TEXFILETYPE TextureDiscoverFileType(const char* fileName);
void TextureEnableAtlas(BOOL enable);
void TextureFreeGxTex(CGxTex* gxTex, const char* name);
void TextureFreeMippedImg(MipBits* bits);
void TextureFreeMippedImg(MipBits* bits, PIXEL_FORMAT format, uint32_t width, uint32_t height);
void TextureGenerateMips(uint32_t width, uint32_t height, uint32_t levelsProvided, uint32_t levelsDesired, MipBits* levelBits);
CGxTex* TextureGetGxTex(HTEXTURE texture, BOOL wait, CStatus* status);
/**
 * How many times a texture in use was given another CGxTex. As long as it is the same, what TextureGetGxTex gave holds for a texture
 * that is not in an atlas.
 */
uint32_t TextureReplacements();
/**
 * How many of its largest levels a texture lacks while video memory is short (TextureLevels).
 */
uint32_t TextureLackedLevels(HTEXTURE texture);
int32_t TextureGetAtlasOffsetAndScale(HTEXTURE texture, C2Vector& offset, float& scale);
uint32_t TextureGetBytesPerBlock(PIXEL_FORMAT format);
int32_t TextureGetDimensions(HTEXTURE texture, uint32_t* width, uint32_t* height, BOOL wait);
const char* TextureGetFilename(HTEXTURE texture);
void TextureGetGxTexFlags(HTEXTURE texture, CGxTexFlags* texFlags);
int32_t TextureGetRefCnt(HTEXTURE texture);
void TextureGetTextureFormats(PIXEL_FORMAT& pixelFormat, EGxTexFormat& gxTexFormat, PIXEL_FORMAT preferredFormat, uint32_t alphaBits);
void TextureGxCacheClear();
void TextureGxCacheFlush();
void TextureIncreasePriority(HTEXTURE texture);
int32_t TextureIsBlob(HTEXTURE texture);
int32_t TextureIsLoaded(HTEXTURE texture);
/** Which files of textures come first while they are not on this computer yet. */
void TextureRank(HTEXTURE texture, Casc::Priority priority);
/** Whether the file of a texture was found damaged. False until TextureIsLoaded says that it is read. */
bool TextureIsUnreadable(HTEXTURE texture);
int32_t TextureIsOpaque(HTEXTURE texture);
int32_t TextureIsReadyNow(HTEXTURE texture);
int32_t TextureIsSame(HTEXTURE texture, FileKey file);
void TextureInitialize();
int32_t TextureLoadBlob(const char* fileName);
int32_t TextureLoadBlpMips(FileKey file, int32_t flags, MipBits** images, uint32_t* width, uint32_t* height, EGxTexFormat* gxTexFormat, int32_t* opaque, uint32_t* alphaBits, PIXEL_FORMAT* pixelFormat);
MipBits* TextureLoadImage(FileKey file, uint32_t* width, uint32_t* height, PIXEL_FORMAT* dataFormat, int32_t* opaque, CStatus* status, uint32_t* alphaBits, int32_t flags);
void TextureNotifyGxRestart();
int32_t TextureOnAtlas(HTEXTURE texture);
TEXFILETYPE TexturePickAlternateFilename(const char* fileName, TEXFILETYPE type, char* newpath, uint32_t size);
EGxTexFormat TexturePixelFormatToGxTexFormat(PIXEL_FORMAT format);
void TextureReportLoadError(const char* type, const char* fileName, CStatus* status);
void TextureSetCacheSize(int32_t size);
/**
 * How the textures of the world are sampled, those there are too, from the next draw on.
 *
 * @param mode  textureFilteringMode: 0 for no mix between two levels, 1 for one, 2 to 5 for an anisotropy of 2, 4, 8 and 16; less where the
 *              device has less
 */
void TextureSetFilteringMode(uint32_t mode);
void TextureSetTextureSubstitutions(const char* from, const char* to);
void TextureSetUserData(HTEXTURE texture, GxTexUserFunc userFunc, void* userArg);
/**
 * Starts to read a texture's file again, for the levels it lacks and should have (TextureLevels::wanted). They are there once it is
 * read; until then the texture keeps what it has.
 *
 * @return false when other files come first: it has to be asked again
 */
bool TextureReadLevels(CTexture* texture);
int32_t TextureUnloadBlob(const char* fileName);
int32_t TextureUpdate(const void* data, void* param);
void UpdateBlpTextureAsync(EGxTexCommand command, uint32_t width, uint32_t h, uint32_t d, uint32_t mipLevel, void* userArg, uint32_t& texelStrideInBytes, const void*& texels);
void UpdateTgaTexture(EGxTexCommand command, uint32_t width, uint32_t height, uint32_t face, uint32_t level, void* userArg, uint32_t& texelStrideInBytes, const void*& texels);
