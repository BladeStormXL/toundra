#include "tools/casc-test/BuiltStorage.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <zlib.h>
#include "engine/casc/NameHash.h"

using Casc::Key;
using Casc::SourceKind;
using File = std::vector<uint8_t>;

namespace {

constexpr size_t PAGE = 4096;

void Big(File& out, uint64_t value, size_t count) {
    for (size_t i = count; i; i--) {
        out.push_back(static_cast<uint8_t>(value >> 8 * (i - 1)));
    }
}

void Little(File& out, uint64_t value, size_t count) {
    for (size_t i = 0; i < count; i++) {
        out.push_back(static_cast<uint8_t>(value >> 8 * i));
    }
}

void Append(File& out, const Key& key, size_t count = 16) {
    out.insert(out.end(), key.bytes.begin(), key.bytes.begin() + static_cast<ptrdiff_t>(count));
}

void Append(File& out, const File& part) {
    out.insert(out.end(), part.begin(), part.end());
}

struct Packed {
    Key content;
    Key stored;
    File bytes;
    uint64_t size;
};

Packed Pack(const BuiltFile& file, const DamageFunc& damage) {
    Packed packed = { Key::Of(file.bytes), {}, {}, file.bytes.size() };
    File rows;
    File blocks;
    uint32_t count = 0;

    for (size_t at = 0; at < file.bytes.size() || !count; count++) {
        const size_t size = std::min<size_t>(file.blockSize, file.bytes.size() - at);
        File block;

        if (file.isPacked) {
            uLongf bytes = compressBound(static_cast<uLong>(size));
            block.resize(1 + bytes);
            block[0] = 'Z';
            compress(block.data() + 1, &bytes, file.bytes.data() + at, static_cast<uLong>(size));
            block.resize(1 + bytes);
        } else {
            block.push_back('N');
            block.insert(block.end(), file.bytes.begin() + static_cast<ptrdiff_t>(at), file.bytes.begin() + static_cast<ptrdiff_t>(at + size));
        }

        Big(rows, block.size(), 4);
        Big(rows, size, 4);
        Append(rows, Key::Of(block));
        Append(blocks, block);
        at += size;
    }

    File& out = packed.bytes;
    out = { 'B', 'L', 'T', 'E' };
    Big(out, 12 + rows.size(), 4);
    out.push_back(0x0F);
    Big(out, count, 3);
    Append(out, rows);
    damage(BuiltPart::Header, out);
    packed.stored = Key::Of(out);
    Append(out, blocks);
    return packed;
}

struct IndexRow {
    Key stored;
    size_t size;
    size_t offset;
};

/// @return the name of the index
Key PutIndex(BuiltStorage& storage, std::vector<IndexRow> rows, size_t offsetBytes, const DamageFunc& damage) {
    std::ranges::sort(rows, {}, &IndexRow::stored);
    const size_t inPage = PAGE / (20 + offsetBytes);
    File out;
    File last;
    File checks;

    for (size_t from = 0; from < rows.size(); from += inPage) {
        File page;

        for (size_t i = from; i < std::min(from + inPage, rows.size()); i++) {
            Append(page, rows[i].stored);
            Big(page, rows[i].size, 4);
            Big(page, rows[i].offset, offsetBytes);
        }

        page.resize(PAGE);
        damage(BuiltPart::Index, page);
        page.resize(PAGE);
        Append(last, rows[std::min(from + inPage, rows.size()) - 1].stored);
        Append(checks, Key::Of(page), 8);
        Append(out, page);
    }

    Append(last, checks);
    Append(out, last);
    File footer;
    Append(footer, Key::Of(last), 8);
    Append(footer, File{ 1, 0, 0, 4, static_cast<uint8_t>(offsetBytes), 4, 16, 8 });
    Little(footer, rows.size(), 4);
    footer.resize(28);
    damage(BuiltPart::Index, footer);
    footer.resize(28);
    Append(out, footer);
    const Key name = Key::Of(footer);
    storage.files[{ SourceKind::Index, name }] = std::move(out);
    return name;
}

File Root(const std::vector<BuiltFile>& files, const std::vector<Packed>& packed, uint32_t version) {
    std::map<std::pair<uint32_t, bool>, std::vector<size_t>> blocks;
    size_t named = 0;

    for (size_t i = 0; i < files.size(); i++) {
        blocks[{ files[i].languages, files[i].name.empty() }].push_back(i);
        named += !files[i].name.empty();
    }

    File out;

    for (const uint32_t number : { 0x4D465354u, 24u, version, static_cast<uint32_t>(files.size()), static_cast<uint32_t>(named), 0u }) {
        Little(out, number, 4);
    }

    for (auto& [kind, members] : blocks) {
        const uint32_t flags = kind.second ? 0x10000000 : 0;
        std::ranges::sort(members, {}, [&](size_t i) { return files[i].number; });
        Little(out, members.size(), 4);

        if (version == 1) {
            Little(out, flags, 4);
            Little(out, kind.first, 4);
        } else {
            Little(out, kind.first, 4);
            Little(out, flags, 4);
            Little(out, 0, 4);
            Little(out, 0, 1);
        }

        uint32_t next = 0;

        for (const size_t i : members) {
            Little(out, files[i].number - next, 4);
            next = files[i].number + 1;
        }

        for (const size_t i : members) {
            Append(out, packed[i].content);
        }

        for (const size_t i : members) {
            if (!kind.second) {
                Little(out, Casc::NameHash(files[i].name), 8);
            }
        }
    }

    return out;
}

File Encoding(std::vector<Packed> packed) {
    std::ranges::sort(packed, {}, &Packed::content);
    packed.erase(std::ranges::unique(packed, {}, &Packed::content).begin(), packed.end());
    File rows;
    File pages;

    for (size_t from = 0; from < packed.size(); from += PAGE / 38) {
        File page;

        for (size_t i = from; i < std::min(from + PAGE / 38, packed.size()); i++) {
            Big(page, 1, 1);
            Big(page, packed[i].size, 5);
            Append(page, packed[i].content);
            Append(page, packed[i].stored);
        }

        page.resize(PAGE);
        Append(rows, packed[from].content);
        Append(rows, Key::Of(page));
        Append(pages, page);
    }

    File out = { 'E', 'N', 1, 16, 16, 0, 4, 0, 4 };
    Big(out, pages.size() / PAGE, 4);
    Big(out, 0, 4);
    Big(out, 0, 1);
    Big(out, 2, 4);
    Append(out, File{ 'n', 0 });
    Append(out, rows);
    Append(out, pages);
    return out;
}

Key PutText(BuiltStorage& storage, const std::string& text, const DamageFunc& damage) {
    File bytes(text.begin(), text.end());
    damage(BuiltPart::Config, bytes);
    const Key key = Key::Of(bytes);
    storage.files[{ SourceKind::Config, key }] = std::move(bytes);
    return key;
}

} // namespace

BuiltStorage BuildStorage(const std::vector<BuiltFile>& files, uint32_t rootVersion, const DamageFunc& damage) {
    constexpr size_t ARCHIVES = 2;
    BuiltStorage storage;
    std::vector<Packed> packed;
    std::vector<IndexRow> rows[ARCHIVES];
    std::vector<IndexRow> alone;
    File archives[ARCHIVES];

    for (size_t i = 0; i < files.size(); i++) {
        packed.push_back(Pack(files[i], damage));
        const Packed& one = packed.back();

        if (files[i].isAlone) {
            storage.files[{ SourceKind::Data, one.stored }] = one.bytes;
            alone.push_back({ one.stored, one.bytes.size(), 0 });
        } else {
            rows[i % ARCHIVES].push_back({ one.stored, one.bytes.size(), archives[i % ARCHIVES].size() });
            Append(archives[i % ARCHIVES], one.bytes);
        }
    }

    BuiltFile root = { "", 0, 0, Root(files, packed, rootVersion), true };
    damage(BuiltPart::Root, root.bytes);
    packed.push_back(Pack(root, [](BuiltPart, File&) {}));
    const Packed packedRoot = packed.back();
    storage.files[{ SourceKind::Data, packedRoot.stored }] = packedRoot.bytes;
    alone.push_back({ packedRoot.stored, packedRoot.bytes.size(), 0 });

    BuiltFile encoding = { "", 0, 0, Encoding(packed), true, false };
    damage(BuiltPart::Encoding, encoding.bytes);
    const Packed packedEncoding = Pack(encoding, [](BuiltPart, File&) {});
    storage.files[{ SourceKind::Data, packedEncoding.stored }] = packedEncoding.bytes;

    std::string names;

    for (size_t i = 0; i < ARCHIVES; i++) {
        const Key name = PutIndex(storage, rows[i], 4, damage);
        storage.files[{ SourceKind::Data, name }] = archives[i];
        names += " " + name.Text();
    }

    storage.cdn = PutText(storage, "# CDN Configuration\n\narchives =" + names + "\nfile-index = " + PutIndex(storage, alone, 0, damage).Text() + "\n", damage);
    storage.build = PutText(storage, "# Build Configuration\n\nroot = " + packedRoot.content.Text() + "\nencoding = " + packedEncoding.content.Text() + " " + packedEncoding.stored.Text() + "\nencoding-size = " + std::to_string(packedEncoding.size) + " " + std::to_string(packedEncoding.bytes.size()) + "\n", damage);
    return storage;
}

void WriteStorage(const BuiltStorage& storage, const std::string& folder) {
    const auto write = [](const std::filesystem::path& path, const File& bytes) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);

        for (const uint8_t byte : bytes) {
            out.put(static_cast<char>(byte));
        }
    };
    const auto text = [](const std::string& from) { return File(from.begin(), from.end()); };
    const std::filesystem::path root(folder);
    write(root / "v2/products/test/versions", text("Region!STRING:0|BuildConfig!HEX:16|CDNConfig!HEX:16|BuildId!DEC:4\nus|" + storage.build.Text() + "|" + storage.cdn.Text() + "|1\n"));
    write(root / "v2/products/test/cdns", text("Name!STRING:0|Path!STRING:0|Hosts!STRING:0\nus|tpr/test|localhost\n"));

    for (const auto& [place, bytes] : storage.files) {
        const std::string name = place.second.Text();
        write(root / "tpr/test" / (place.first == SourceKind::Config ? "config" : "data") / name.substr(0, 2) / name.substr(2, 2) / (name + (place.first == SourceKind::Index ? ".index" : "")), bytes);
    }
}

namespace {

class MemoryFile : public Casc::SourceFile {
    public:
    explicit MemoryFile(const File& bytes) : m_bytes(bytes) {}
    uint64_t GetSize() const override { return this->m_bytes.size(); }

    Casc::ReadResult ReadAt(uint64_t at, std::span<uint8_t> out) const override {
        if (!Casc::Fits(this->m_bytes.size(), at, out.size())) {
            return Casc::ReadResult::Missing;
        }

        std::copy_n(this->m_bytes.begin() + static_cast<ptrdiff_t>(at), out.size(), out.begin());
        return Casc::ReadResult::Read;
    }

    private:
    const File& m_bytes;
};

} // namespace

bool BuiltSource::ReadCurrent(Key& build, Key& cdn, std::string&) {
    build = this->m_storage.build;
    cdn = this->m_storage.cdn;
    return true;
}

std::unique_ptr<Casc::SourceFile> BuiltSource::Open(SourceKind kind, const Key& key) const {
    const auto found = this->m_storage.files.find({ kind, key });
    return found == this->m_storage.files.end() ? nullptr : std::make_unique<MemoryFile>(found->second);
}
