#include "engine/casc/Lists.h"
#include <algorithm>
#include <cstddef>

namespace Casc {

namespace {

bool Refuse(std::string& error, const char* reason) {
    error = reason;
    return false;
}

// ---- Root

/// "MFST", the lowest byte first as the numbers of the file.
constexpr uint32_t ROOT_MAGIC = 0x4D465354;

struct RootHeader {
    uint32_t magic;
    uint32_t headerSize;
    uint32_t version;
    uint32_t count;
    uint32_t named;
    uint32_t padding;
};

constexpr uint32_t BLOCK_WITHOUT_NAMES = 0x10000000;

struct RootBlock {
    uint32_t count;
    uint32_t flags;
    uint32_t languages;
};

bool ReadRootBlock(Bytes file, size_t& at, uint32_t version, RootBlock& block) {
    if (version == 1) {
        if (!Fits(file.size(), at, 12)) {
            return false;
        }

        block = { Load<uint32_t>(file, at), Load<uint32_t>(file, at + 4), Load<uint32_t>(file, at + 8) };
        at += 12;
        return true;
    }

    // Version 2: the languages come first, and the flags are cut in three.
    if (!Fits(file.size(), at, 17)) {
        return false;
    }

    block = { Load<uint32_t>(file, at), Load<uint32_t>(file, at + 8) | Load<uint32_t>(file, at + 12) | static_cast<uint32_t>(file[at + 16]) << 17, Load<uint32_t>(file, at + 4) };
    at += 17;
    return true;
}

// ---- Encoding

constexpr size_t ENCODING_HEADER = 22;
constexpr size_t PAGE = 4096;
/// The first key and the MD5 of each page.
constexpr size_t PAGE_ROW = 32;
/// The number of keys, the size of the content, its key.
constexpr size_t CONTENT_HEAD = 22;

// ---- Index

constexpr size_t FOOTER = 28;
constexpr size_t SHORT_HASH = 8;

bool SameShortHash(Bytes bytes, Bytes hash) {
    return std::equal(hash.begin(), hash.begin() + SHORT_HASH, Key::Of(bytes).bytes.begin());
}

} // namespace

bool ReadRoot(Bytes file, LargeVector<RootEntry>& out, std::string& error) {
    if (file.size() < sizeof(RootHeader)) {
        return Refuse(error, "the root file is shorter than its header");
    }

    const auto header = Load<RootHeader>(file);

    if (header.magic != ROOT_MAGIC || header.headerSize != sizeof(RootHeader) || header.version < 1 || header.version > 2) {
        return Refuse(error, "the root file has a form that is not known");
    }

    if (header.count > MOST_FILES) {
        return Refuse(error, "the root file has too many files");
    }

    // A file without a name takes 20 bytes: what the header says is no larger than the file.
    if (header.count > file.size() / 20) {
        return Refuse(error, "the root file is shorter than it says");
    }

    out.clear();
    out.reserve(header.count);

    for (size_t at = sizeof(RootHeader); at < file.size();) {
        RootBlock block;

        if (!ReadRootBlock(file, at, header.version, block)) {
            return Refuse(error, "a block of the root file goes past its end");
        }

        const bool named = !(block.flags & BLOCK_WITHOUT_NAMES);
        const uint64_t bytes = static_cast<uint64_t>(block.count) * (named ? 28 : 20);

        if (!Fits(file.size(), at, bytes) || out.size() + block.count > header.count) {
            return Refuse(error, "a block of the root file goes past its end");
        }

        const size_t contents = at + static_cast<size_t>(block.count) * 4;
        const size_t names = contents + static_cast<size_t>(block.count) * sizeof(Key);
        uint32_t number = 0;

        for (size_t i = 0; i < block.count; i++) {
            number += Load<uint32_t>(file, at + i * 4);
            out.push_back({ Load<Key>(file, contents + i * sizeof(Key)), named ? Load<uint64_t>(file, names + i * 8) : 0, number, block.languages });
            number++;
        }

        at += static_cast<size_t>(bytes);
    }

    if (out.size() != header.count) {
        return Refuse(error, "the root file holds fewer files than it says");
    }

    return true;
}

bool ReadEncoding(Bytes file, LargeVector<EncodingEntry>& out, std::string& error) {
    if (file.size() < ENCODING_HEADER || file[0] != 'E' || file[1] != 'N') {
        return Refuse(error, "the encoding file has no header");
    }

    if (file[2] != 1 || file[3] != sizeof(Key) || file[4] != sizeof(Key) || LoadBig(file, 5, 2) * 1024 != PAGE) {
        return Refuse(error, "the encoding file has a form that is not known");
    }

    const uint64_t pages = LoadBig(file, 9, 4);
    const uint64_t rows = ENCODING_HEADER + LoadBig(file, 18, 4);

    if (!Fits(file.size(), rows, pages * (PAGE_ROW + PAGE))) {
        return Refuse(error, "the encoding file is shorter than it says");
    }

    out.clear();
    out.reserve(static_cast<size_t>(std::min<uint64_t>(pages * (PAGE / (CONTENT_HEAD + sizeof(Key))), MOST_FILES)));

    for (uint64_t i = 0; i < pages; i++) {
        const Bytes page = file.subspan(static_cast<size_t>(rows + pages * PAGE_ROW + i * PAGE), PAGE);

        for (size_t at = 0; at + CONTENT_HEAD <= PAGE && page[at];) {
            const size_t keys = page[at];

            if (!Fits(PAGE, at + CONTENT_HEAD, keys * sizeof(Key))) {
                return Refuse(error, "an entry of the encoding file goes past its page");
            }

            if (out.size() + keys > MOST_FILES) {
                return Refuse(error, "the encoding file has too many contents");
            }

            for (size_t key = 0; key < keys; key++) {
                out.push_back({ Load<Key>(page, at + 6), Load<Key>(page, at + CONTENT_HEAD + key * sizeof(Key)), LoadBig(page, at + 1, 5) });
            }

            at += CONTENT_HEAD + keys * sizeof(Key);
        }
    }

    return true;
}

bool ReadIndex(Bytes file, const Key& name, LargeVector<IndexEntry>& out, bool& alone, std::string& error) {
    if (file.size() < FOOTER || Key::Of(file.last(FOOTER)) != name) {
        return Refuse(error, "an index does not match its name");
    }

    const Bytes footer = file.last(FOOTER);
    const size_t offsetBytes = footer[12];

    if (footer[8] != 1 || footer[11] * 1024 != PAGE || (offsetBytes != 0 && offsetBytes != 4) || footer[13] != 4 || footer[14] != sizeof(Key) || footer[15] != SHORT_HASH) {
        return Refuse(error, "an index has a form that is not known");
    }

    const size_t count = Load<uint32_t>(footer, 16);
    const size_t length = sizeof(Key) + 4 + offsetBytes;
    const size_t inPage = PAGE / length;
    const size_t pages = (count + inPage - 1) / inPage;
    const size_t contents = pages * PAGE;

    if (contents + pages * (sizeof(Key) + SHORT_HASH) + FOOTER != file.size()) {
        return Refuse(error, "an index has not the size it says");
    }

    if (!SameShortHash(file.subspan(contents, pages * (sizeof(Key) + SHORT_HASH)), footer)) {
        return Refuse(error, "an index is damaged");
    }

    alone = !offsetBytes;
    out.clear();
    out.reserve(count);

    for (size_t page = 0; page < pages; page++) {
        const Bytes rows = file.subspan(page * PAGE, PAGE);

        if (!SameShortHash(rows, file.subspan(contents + pages * sizeof(Key) + page * SHORT_HASH, SHORT_HASH))) {
            return Refuse(error, "a page of an index is damaged");
        }

        for (size_t i = 0; i < inPage && out.size() < count; i++) {
            const size_t at = i * length;
            out.push_back({ Load<Key>(rows, at), static_cast<uint32_t>(LoadBig(rows, at + sizeof(Key), 4)), static_cast<uint32_t>(LoadBig(rows, at + sizeof(Key) + 4, offsetBytes)) });
        }
    }

    return true;
}

} // namespace Casc
