// HookList: makes the list of the functions a hook can be put on, from the finished program and its .pdb, and proves the list true.
//
//   HookList <program> --source <folder of the sources> [--marked <folder or file>]... [--not <folder or file>]...
//            [--put 1]            puts the list the client reads into the program, once after each link, when everything holds
//            [--text <file>]      the same for people: name, signature, numbers, file and line, comment
//            [--lenient 1]        says what does not hold, and answers 0 all the same
//            [--points <file>]    the points promised to the extensions: fails when one is gone or has another signature
//            [--header <file> --functions <function>;<function>... [--structures <class>;<class>...]]
//                                 a function: [Word=]name[(start of its arguments], with the name of its file and ! in front when several files
//                                 have one, the start of its arguments as the list writes them when it has several forms, and Word for the
//                                 header when its own name does not do: SetTextureFile=CSimpleTexture::SetTexture(CSimpleTexture*, const char*
//                                 a C header for these functions: a type for each, its name and its numbers; the structures with their fields
//            [--headers <folder> --client <name> --build <number> --commit <text> [--threads <file>]]
//                                 the C++ headers of all the functions that can be hooked, see Headers.h; `threads` names those that run on
//                                 other threads than the main one, a * for any text: what they call is said to do so too
//            [--built <folder>]   where the sources were when the program was made, if that is not where they are now
//
// Exit code: 0 done, 1 wrong arguments or files, 2 a promise or the proof does not hold (each reason is printed).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include "Headers.h"
#include "Pdb.h"
#include "ProgramFile.h"
#include "game/extensions/HookListFormat.h"

namespace {
    // The version of Windows the linker writes in a program that waits for its list (cmake/Hooks.cmake).
    constexpr uint16_t UNFINISHED = 99;

    struct Program {
        std::vector<uint8_t> bytes;
        std::vector<ProgramFile::Section> sections;
        uint8_t identity[16] = {};
        uint32_t age = 0;

        template <class T> T At(size_t offset) const {
            T value{};

            if (offset + sizeof(T) <= this->bytes.size()) {
                memcpy(&value, this->bytes.data() + offset, sizeof(T));
            }

            return value;
        }

        // Writes the program again with the list in a section of its own at its end, and with the version of Windows it needs, for which the
        // linker wrote one that is none: whole or not at all. Answers why not, or nothing. Every other byte stays, so do the identity and the
        // addresses; a section of the linker is never moved.
        std::string Put(const std::string& path, const std::vector<uint8_t>& list) {
            const size_t place = this->At<uint32_t>(ProgramFile::PLACE_OF_HEADERS);
            auto pe = this->At<ProgramFile::Headers>(place);
            const size_t table = place + ProgramFile::OPTIONAL_START + pe.optionalSize;
            const size_t mine = table + this->sections.size() * sizeof(ProgramFile::Section);
            const auto up = [](size_t value, uint32_t to) { return static_cast<uint32_t>((value + to - 1) / to * to); };

            if (std::any_of(this->sections.begin(), this->sections.end(), [](const ProgramFile::Section& one) { return !memcmp(one.name, HookList::SECTION, sizeof(one.name)); })) {
                return "it holds a list already: link it again";
            }

            if (pe.subsystemMajor != UNFINISHED) {
                return "it was not linked to be given a list, see cmake/Hooks.cmake";
            }

            if (mine + sizeof(ProgramFile::Section) > pe.headersSize) {
                return "its headers have no room for one more section";
            }

            ProgramFile::Section section{};
            memcpy(section.name, HookList::SECTION, sizeof(section.name));
            section.virtualSize = static_cast<uint32_t>(list.size());
            section.address = pe.imageSize;
            section.rawSize = up(list.size(), pe.fileAlignment);
            section.rawStart = up(this->bytes.size(), pe.fileAlignment);
            section.characteristics = ProgramFile::HOLDS_DATA | ProgramFile::IS_READ;
            pe.sectionCount++;
            pe.dataSize += section.rawSize;
            pe.imageSize = up(section.address + list.size(), pe.sectionAlignment);
            pe.subsystemMajor = pe.systemMajor;
            pe.subsystemMinor = pe.systemMinor;
            pe.checkSum = 0; // none: only drivers need one

            std::vector<uint8_t> whole = this->bytes;
            whole.resize(section.rawStart + section.rawSize);
            memcpy(whole.data() + place, &pe, sizeof(pe));
            memcpy(whole.data() + mine, &section, sizeof(section));
            memcpy(whole.data() + section.rawStart, list.data(), list.size());
            const std::string beside = path + ".new";
            FILE* const file = fopen(beside.c_str(), "wb");
            const bool isWritten = file && fwrite(whole.data(), 1, whole.size(), file) == whole.size();

            const bool isWhole = file && !fclose(file) && isWritten;
            std::error_code failed;

            if (isWhole) {
                std::filesystem::rename(beside, path, failed);
            }

            if (!isWhole || failed) {
                std::filesystem::remove(beside, failed);
                return "it cannot be written";
            }

            return "";
        }

        const uint8_t* Memory(uint32_t address, uint32_t size) const {
            for (const ProgramFile::Section& section : this->sections) {
                if (address >= section.address && address + size <= section.address + section.rawSize) {
                    return this->bytes.data() + section.rawStart + (address - section.address);
                }
            }

            return nullptr;
        }

        // Whether this function calls the one at `to`, by the usual call of the compiler.
        bool Calls(uint32_t address, uint32_t size, uint32_t to) const {
            const uint8_t* const code = this->Memory(address, size);

            for (uint32_t i = 0; code && i + 5 <= size; i++) {
                int32_t distance = 0;
                memcpy(&distance, code + i + 1, sizeof(distance));

                if (code[i] == 0xE8 && address + i + 5 + distance == to) {
                    return true;
                }
            }

            return false;
        }

        // The places this function calls or goes on to, by the usual instructions of the compiler.
        std::vector<uint32_t> Called(uint32_t address, uint32_t size) const {
            std::vector<uint32_t> out;
            const uint8_t* const code = this->Memory(address, size);

            for (uint32_t i = 0; code && i + 5 <= size; i++) {
                if (code[i] == 0xE8 || code[i] == 0xE9) {
                    int32_t distance = 0;
                    memcpy(&distance, code + i + 1, sizeof(distance));
                    out.push_back(address + i + 5 + distance);
                }
            }

            return out;
        }

        // Whether this function is nothing but the instruction that stops the program.
        bool Stops(uint32_t address) const {
            const uint8_t* const code = this->Memory(address, 4);
            return code && (this->HasPlace(address) ? code[2] == 0x0F && code[3] == 0x0B : code[0] == 0x0F && code[1] == 0x0B);
        }

        bool Load(const char* path) {
            std::ifstream in(path, std::ios::binary);
            this->bytes.assign(std::istreambuf_iterator<char>(in), {});
            const size_t at = this->At<uint32_t>(ProgramFile::PLACE_OF_HEADERS);
            const ProgramFile::Headers head = this->At<ProgramFile::Headers>(at);

            if (head.signature != ProgramFile::SIGNATURE) {
                return false;
            }

            for (int i = 0; i < head.sectionCount; i++) {
                this->sections.push_back(this->At<ProgramFile::Section>(at + sizeof(ProgramFile::Headers) + i * sizeof(ProgramFile::Section)));
            }

            const ProgramFile::Directory debug = head.directories[ProgramFile::DIRECTORY_OF_DEBUG];

            for (uint32_t i = 0; i < debug.size / sizeof(ProgramFile::Debug); i++) {
                const uint8_t* const entry = this->Memory(debug.address + i * sizeof(ProgramFile::Debug), sizeof(ProgramFile::Debug));

                if (entry) {
                    const ProgramFile::Debug one = this->At<ProgramFile::Debug>(entry - this->bytes.data());

                    if (one.type == ProgramFile::DEBUG_IS_PDB && this->At<uint32_t>(one.rawStart) == 0x53445352) {
                        memcpy(this->identity, this->bytes.data() + one.rawStart + 4, 16);
                        this->age = this->At<uint32_t>(one.rawStart + 20);
                        return true;
                    }
                }
            }

            return false;
        }

        bool HasPlace(uint32_t address) const {
            const uint8_t* const code = this->Memory(address - HookList::PLACE_BEFORE, HookList::PLACE_BEFORE + 2);

            if (!code || address % 16 || code[16] != 0x66 || code[17] != 0x90) {
                return false;
            }

            // As game/extensions/HooksTable.cpp wants to find them: sixteen instructions that do nothing.
            return std::all_of(code, code + HookList::PLACE_BEFORE, [](uint8_t byte) { return byte == 0x90; });
        }
    };

    struct Listed {
        const Pdb::Function* function;
        std::string file; // from the folder of the sources
        std::string signature;
        std::string comment;
        std::string point;
        uint32_t address;
        uint32_t flags;
        bool isMarked;
    };

    // The lines of the source files, read once.
    struct Sources {
        std::string root;
        std::map<std::string, std::vector<std::string>> files;

        const std::vector<std::string>& Lines(const std::string& file) {
            auto found = this->files.find(file);

            if (found == this->files.end()) {
                std::vector<std::string> lines;
                std::ifstream in(this->root + "/" + file);

                for (std::string line; std::getline(in, line);) {
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }

                    lines.push_back(line);
                }

                found = this->files.emplace(file, std::move(lines)).first;
            }

            return found->second;
        }

        // The line that names a function. Its first code may be of a line further down, when nothing is done with its arguments before.
        static size_t NamedAt(const std::vector<std::string>& lines, const Listed& listed) {
            const size_t code = std::min<size_t>(listed.function->line, lines.size());
            std::string name = listed.function->name.substr(0, listed.function->name.find('<'));

            if (const size_t scope = name.rfind("::"); scope != std::string::npos) {
                name.erase(0, scope + 2);
            }

            for (size_t at = code; at > 0 && code - at < 24; at--) {
                if (lines[at - 1].find(name + "(") != std::string::npos) {
                    return at;
                }
            }

            return code;
        }

        // What stands right above a function: the lines of its declaration, its marks, its comment.
        void Above(Listed& listed) {
            const std::vector<std::string>& lines = this->Lines(listed.file);
            std::vector<std::string> comment;

            for (size_t at = NamedAt(lines, listed), first = at; at > 0 && first - at < 24; at--) {
                std::string line = lines[at - 1];
                line.erase(0, line.find_first_not_of(" \t"));

                if (at != first && (line.empty() || line[0] == '}' || line[0] == '#' || line.back() == ';')) {
                    break;
                }

                if (const size_t mark = line.find("HOOK_POINT(\""); mark == 0) {
                    listed.point = line.substr(12, line.find('"', 12) - 12);
                } else if (!line.compare(0, 9, "HOOK_KEPT")) {
                    listed.flags |= HookList::KEPT;
                } else if (!line.compare(0, 2, "//") || !line.compare(0, 1, "*") || !line.compare(0, 2, "/*")) {
                    const size_t text = line.find_first_not_of("/* \t");

                    if (text != std::string::npos && line.find("*/") != 0) {
                        comment.push_back(line.substr(text));
                    }
                } else if (!comment.empty()) {
                    break;
                }
            }

            for (auto line = comment.rbegin(); line != comment.rend(); ++line) {
                listed.comment += (listed.comment.empty() ? "" : " ") + *line;
            }
        }
    };

    std::string Forward(std::string path) {
        std::replace(path.begin(), path.end(), '\\', '/');
        return path;
    }

    // Without regard to case, as the names of files on Windows.
    bool StartsWith(const std::string& text, const std::string& start) {
        const auto same = [](char a, char b) { return tolower(static_cast<unsigned char>(a)) == tolower(static_cast<unsigned char>(b)); };
        return text.size() >= start.size() && std::equal(start.begin(), start.end(), text.begin(), same);
    }

    bool Under(const std::string& file, const std::vector<std::string>& paths) {
        return std::any_of(paths.begin(), paths.end(), [&](const std::string& path) { return !(file + "/").compare(0, path.size() + 1, path + "/"); });
    }

    // Whether a name is the one asked for, in which each * stands for any text.
    bool Fits(std::string_view name, std::string_view asked) {
        const size_t star = asked.find('*');

        if (star == std::string_view::npos) {
            return name == asked;
        }

        if (name.substr(0, star) != asked.substr(0, star)) {
            return false;
        }

        name.remove_prefix(star);
        asked.remove_prefix(star + 1);

        for (size_t at = 0; at <= name.size(); at++) {
            if (Fits(name.substr(at), asked)) {
                return true;
            }
        }

        return false;
    }

    std::vector<std::string> Split(const std::string& text) {
        std::vector<std::string> out;
        std::stringstream in(text);

        for (std::string part; std::getline(in, part, ';');) {
            out.push_back(part);
        }

        return out;
    }

    // ---- The header of a modder

    struct HeaderWriter {
        const Pdb& pdb;
        std::string types;                // the structures written whole
        std::set<std::string> declared;   // those only named
        std::set<std::string> written;
        std::vector<std::string> notes;

        static std::string Word(std::string name) {
            for (char& c : name) {
                if (!isalnum(static_cast<uint8_t>(c))) {
                    c = '_';
                }
            }

            return name;
        }

        // A type as C writes it. A structure passed by value, or a member of one, is written whole first.
        std::string Type(uint32_t type, bool byValue = true) {
            int kind = 0;
            bool isConst = false;
            const uint32_t to = this->pdb.Pointed(type, kind, isConst);

            if (kind) {
                const std::string name = this->Type(to, false);
                return (isConst ? "const " : "") + name + (name.back() == '*' ? "*" : " *");
            }

            uint32_t underlying = 0;

            if (type >= 0x1000 && this->pdb.EnumOf(type, underlying)) {
                return this->Type(underlying);
            }

            bool ignored = false;
            type = this->pdb.WithoutConst(type, ignored);

            if (type < 0x1000) {
                static const std::map<std::string, std::string> plain = { { "bool", "uint8_t" }, { "unsigned int", "uint32_t" }, { "int", "int32_t" }, { "unsigned long long", "uint64_t" },
                    { "long long", "int64_t" }, { "unsigned short", "uint16_t" }, { "short", "int16_t" }, { "unsigned char", "uint8_t" }, { "signed char", "int8_t" }, { "char16_t", "uint16_t" }, { "char32_t", "uint32_t" }, { "unsigned long", "uint32_t" }, { "long", "int32_t" } };
                const std::string name = this->pdb.TypeName(type);
                auto found = plain.find(name);
                return found == plain.end() ? name : found->second;
            }

            if (const Pdb::Class* found = this->pdb.ClassOf(type, false); found && byValue) {
                this->Structure(*found);
                return Word(found->name);
            }

            const std::string name = this->pdb.TypeName(type);

            if (name.find("function ") == 0 || name.find('?') != std::string::npos || name.find("::*") != std::string::npos) {
                return "void";
            }

            this->declared.insert(Word(name));
            return Word(name);
        }

        // Every field at its own offset, the parts left out filled. Bit fields are left as their whole number.
        void Fields(const Pdb::Class& of, uint64_t start, std::string& out, uint64_t& at, std::set<std::string>& names, int& fill) {
            for (const Pdb::Field& field : of.fields) {
                const uint64_t offset = start + field.offset;

                if (field.isBase) {
                    if (const Pdb::Class* base = this->pdb.ClassOf(field.type, false)) {
                        this->Fields(*base, offset, out, at, names, fill);
                    }

                    continue;
                }

                const uint64_t size = this->pdb.TypeSize(field.type);

                if (offset < at || !size || this->pdb.IsHidden(of, field)) {
                    continue; // another member of a union, or the next bits of the same number
                }

                if (offset > at) {
                    out += "    uint8_t fill" + std::to_string(fill++) + "[" + std::to_string(offset - at) + "];\n";
                }

                uint32_t element = field.type;
                uint64_t count = 0;
                std::string dimensions;

                for (uint32_t inner = element; this->pdb.ArrayOf(inner, element, count); inner = element) {
                    dimensions += "[" + std::to_string(count) + "]";
                }

                std::string name = Word(field.name);

                while (!names.insert(name).second || name.empty()) {
                    name += "_";
                }

                std::string type;
                const Pdb::Class* const inside = this->pdb.ClassOf(element, false);

                // A class inside another stays bytes, unless it is small: the header would carry half the client.
                if (inside && inside->size > 64) {
                    type = "uint8_t";
                    dimensions += "[" + std::to_string(inside->size) + "]";
                } else {
                    type = this->Type(element);
                }

                char line[64];
                snprintf(line, sizeof(line), " /* 0x%llX */", static_cast<unsigned long long>(offset));
                out += "    " + type + (type.back() == '*' ? "" : " ") + name + dimensions + ";" + line + (field.bits ? " /* bits */" : "") + "\n";
                at = offset + size;
            }
        }

        void Structure(const Pdb::Class& of) {
            const std::string name = Word(of.name);

            if (!this->written.insert(name).second) {
                return;
            }

            std::string body;
            uint64_t at = 0;
            std::set<std::string> names;
            int fill = 0;

            if (of.hasVtable && (of.fields.empty() || of.fields[0].offset >= 8)) {
                body = "    const void *vtable; /* 0x0 */\n";
                at = 8;
            }

            this->Fields(of, 0, body, at, names, fill);

            if (at < of.size) {
                body += "    uint8_t fill" + std::to_string(fill) + "[" + std::to_string(of.size - at) + "];\n";
            }

            this->types += "struct " + name + " { /* " + std::to_string(of.size) + " bytes */\n" + body + "};\nHOOK_SIZE_IS(" + name + ", " + std::to_string(of.size) + ");\n\n";
        }

        bool IsAddress(const Listed& listed, uint32_t type) {
            const Pdb::Passed passed = this->pdb.PassedOf(type);

            if (passed.isInDoubt) {
                this->notes.push_back(listed.function->name + ": " + passed.one->name + " is written as its address; when its copy and its destructor are \"= default\" it goes by its bytes: look at it");
            }

            return passed.isAddress;
        }

        std::string Function(const Listed& listed, const std::string& word, const std::string& name) {
            const Pdb::Signature signature = this->pdb.SignatureOf(listed.function->type);
            std::string arguments;
            std::string result = this->Type(signature.result);
            // Such a class comes back where the caller says, whatever its size; C returns a small one in a register.
            if (this->IsAddress(listed, signature.result)) {
                result += " *";
                arguments = result + "result";
            }

            for (size_t i = 0; i < signature.arguments.size(); i++) {
                const uint32_t type = signature.arguments[i];
                arguments += (arguments.empty() ? "" : ", ") + this->Type(type) + (this->IsAddress(listed, type) ? " *" : "") + (i == 0 && signature.isMember ? " self" : "");
            }

            char numbers[256];
            snprintf(numbers, sizeof(numbers), "#define %s_SIGNATURE 0x%016llXull\n#define %s_LAYOUT 0x%016llXull\n", word.c_str(), static_cast<unsigned long long>(HookList::Hash(listed.signature)), word.c_str(), static_cast<unsigned long long>(this->pdb.Layout(listed.function->type)));
            return "/* " + listed.file + ":" + std::to_string(listed.function->line) + (listed.comment.empty() ? "" : "\n * " + listed.comment) + "\n * " + listed.signature + " */\n#define " + word + "_NAME \"" + name + "\"\n" + numbers + "typedef " +
                   result + (result.back() == '*' ? "" : " ") + "(*" + word + "_fn)(" + (arguments.empty() ? "void" : arguments) + ");\n\n";
        }
    };
}

int main(int argc, char** argv) {
    std::string program, text, points, header, functions, structures, headers, threads, built;
    HeaderVersion version;
    Sources sources;
    std::vector<std::string> marked, left;
    bool isLenient = false, isPut = false;

    for (int i = 1; i < argc; i++) {
        const std::string option = argv[i];
        const std::string value = i + 1 < argc ? argv[i + 1] : "";

        if (option[0] != '-') {
            program = option;
            continue;
        }

        i++;

        if (option == "--source") sources.root = Forward(value);
        else if (option == "--marked") marked.push_back(value);
        else if (option == "--not") left.push_back(value);
        else if (option == "--put") isPut = value == "1";
        else if (option == "--lenient") isLenient = value == "1";
        else if (option == "--text") text = value;
        else if (option == "--points") points = value;
        else if (option == "--header") header = value;
        else if (option == "--functions") functions = value;
        else if (option == "--structures") structures = value;
        else if (option == "--headers") headers = value;
        else if (option == "--client") version.client = value;
        else if (option == "--build") version.build = value;
        else if (option == "--commit") version.commit = value;
        else if (option == "--threads") threads = value;
        else if (option == "--built") built = Forward(value);
        else { fprintf(stderr, "unknown option %s\n", option.c_str()); return 1; }
    }

    Program image;
    Pdb pdb;
    std::string error;

    if (program.empty() || sources.root.empty() || !image.Load(program.c_str())) {
        fprintf(stderr, "HookList <program> --source <folder> ...: the program must have been linked with a .pdb\n");
        return 1;
    }

    if (!pdb.Load((program.substr(0, program.rfind('.')) + ".pdb").c_str(), error)) {
        fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    if (memcmp(pdb.identity, image.identity, 16)) {
        fprintf(stderr, "the .pdb is not that of the program\n");
        return 1;
    }

    if (built.empty()) {
        built = sources.root;
    }

    std::map<std::string, std::string> copied; // name and signature, and the first function that holds a copy

    for (const Pdb::Copy& copy : pdb.copies) {
        copied.emplace(copy.name + "\t" + copy.signature, copy.into);
    }

    std::vector<Listed> list;
    std::vector<std::string> broken;
    std::set<std::pair<uint32_t, std::string>> seen;

    for (const Pdb::Function& function : pdb.functions) {
        const std::string path = Forward(function.file);

        // What the compiler makes for the start and the end of the program, or of the condition of an __except, is no function of the sources.
        if (function.name.find("`dynamic ") != std::string::npos || !function.name.compare(0, 8, "_GLOBAL_") || !function.name.compare(0, 7, "__filt_") || !function.name.compare(0, 6, "__fin_")) {
            continue;
        }

        if (!function.section || function.section > image.sections.size() || path.size() <= built.size() || !StartsWith(path, built)) {
            continue;
        }

        Listed one{ &function, path.substr(built.size() + 1), pdb.SignatureText(function.type), "", "", image.sections[function.section - 1].address + function.offset, 0, false };
        const bool isBody = one.file.size() > 4 && !one.file.compare(one.file.size() - 4, 4, ".cpp");

        // What a header holds is written to be copied into its callers.
        if (!isBody || (one.file.compare(0, 5, "game/") && one.file.compare(0, 7, "engine/")) || !seen.insert({ one.address, function.name }).second) {
            continue;
        }

        one.isMarked = Under(one.file, marked) && !Under(one.file, left);
        sources.Above(one);

        if (!image.HasPlace(one.address)) {
            one.flags |= HookList::NO_PLACE;

            if (one.isMarked && !(one.flags & HookList::KEPT)) {
                broken.push_back(one.file + ":" + std::to_string(function.line) + ": " + function.name + " is in a marked file and has no place");
            }
        } else if (one.flags & HookList::KEPT) {
            broken.push_back(one.file + ":" + std::to_string(function.line) + ": " + function.name + " is marked HOOK_KEPT and has a place");
        }

        // Written inside its class or as a template: the compiler may copy it, whether it did here or not.
        if (!function.isNeverCopied || copied.count(function.name + "\t" + one.signature)) {
            one.flags |= HookList::COPIED;
        }

        if (pdb.SignatureOf(function.type).isVariadic) {
            one.flags |= HookList::VARIADIC;
        }

        list.push_back(std::move(one));
    }

    // A destructor has two bodies: the second calls the first and gives the memory back. A hook on the first meets both. That of a class
    // nobody can make only stops the program.
    std::set<uint32_t> second;
    std::map<std::string, std::vector<const Listed*>> named;

    for (const Listed& one : list) {
        named[one.function->name].push_back(&one);
    }

    for (const Listed& one : list) {
        for (const Listed* const same : named[one.function->name]) {
            const Listed& other = *same;

            if (one.address != other.address && one.function->line == other.function->line && one.function->name == other.function->name && one.file == other.file && (image.Stops(one.address) || image.Calls(one.address, one.function->size, other.address))) {
                second.insert(one.address);
            }
        }
    }

    std::erase_if(list, [&](const Listed& one) { return second.count(one.address) != 0; });

    // ---- The points: each mark of the sources on one function, each promise kept.

    std::map<std::string, const Listed*> found;

    for (const Listed& one : list) {
        if (one.point.empty()) {
            continue;
        }

        if (!found.emplace(one.point, &one).second) {
            broken.push_back("the point " + one.point + " is on two functions");
        }

        // Asked for a header alone, it is not told which files are marked.
        if ((!one.isMarked && !marked.empty()) || (one.flags & (HookList::NO_PLACE | HookList::COPIED | HookList::VARIADIC))) {
            broken.push_back("the point " + one.point + " is on " + one.function->name + ", which cannot carry a hook: " + (!one.isMarked ? "its file is not marked" : one.flags & HookList::NO_PLACE ? "no place" : one.flags & HookList::COPIED ? "it is written inline" : "a varying number of arguments"));
        }
    }

    if (!points.empty()) {
        std::ifstream in(points);
        std::set<std::string> promised;

        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            if (line.empty() || line[0] == '#') {
                continue;
            }

            const size_t tab = line.find('\t');
            const std::string name = line.substr(0, tab);
            const std::string signature = tab == std::string::npos ? "" : line.substr(tab + 1);
            auto point = found.find(name);
            promised.insert(name);

            if (point == found.end()) {
                broken.push_back("the point " + name + " is promised and is on no function of the program");
            } else if (point->second->signature != signature) {
                broken.push_back("the point " + name + " changed: promised " + signature + ", now " + point->second->signature + " (" + point->second->function->name + ")");
            }
        }

        if (!in.eof()) {
            broken.push_back("cannot read " + points);
        }

        for (const auto& [name, one] : found) {
            if (!promised.count(name)) {
                broken.push_back("the point " + name + " is new: write it in " + points + " as\n" + name + "\t" + one->signature);
            }
        }
    }

    // ---- The files

    uint32_t counts[5] = {}; // hookable, copied, kept, without a place, variadic

    for (const Listed& one : list) {
        counts[one.flags & HookList::KEPT ? 2 : one.flags & HookList::NO_PLACE ? 3 : one.flags & HookList::COPIED ? 1 : one.flags & HookList::VARIADIC ? 4 : 0]++;
    }

    std::vector<uint8_t> putList;
    std::map<std::pair<uint64_t, uint64_t>, uint32_t> same;
    const auto inFile = [](const Listed& one) { return one.file.substr(one.file.rfind('/') + 1) + "!" + one.function->name; };

    for (const Listed& one : list) {
        same[{ HookList::Hash(one.function->name), HookList::Hash(one.signature) }]++;
    }

    if (isPut) {
        std::vector<HookList::Entry> entries;
        std::string texts;

        for (const Listed& one : list) {
            HookList::Entry entry{ HookList::Hash(one.function->name), HookList::Hash(one.signature), pdb.Layout(one.function->type), one.address, one.flags, one.function->line, static_cast<uint32_t>(texts.size()) };
            texts += one.function->name + '\0' + one.signature + '\0' + one.file + '\0';
            entries.push_back(entry);

            // The same name in two files: told apart by the file.
            if (same[{ entry.name, entry.signature }] > 1) {
                entry.name = HookList::Hash(inFile(one));
                entries.push_back(entry);
            }

            if (!one.point.empty()) {
                entry.name = HookList::Hash(one.point);
                entry.flags |= HookList::POINT;
                entries.push_back(entry);
            }
        }

        std::stable_sort(entries.begin(), entries.end(), [](const HookList::Entry& a, const HookList::Entry& b) { return a.name != b.name ? a.name < b.name : a.signature < b.signature; });
        HookList::Header head{};
        memcpy(head.magic, HookList::MAGIC, sizeof(head.magic));
        memcpy(head.identity, image.identity, sizeof(head.identity));
        head.age = image.age;
        head.entries = static_cast<uint32_t>(entries.size());
        head.textSize = static_cast<uint32_t>(texts.size());

        const size_t entriesSize = entries.size() * sizeof(entries[0]);
        putList.resize(sizeof(head) + entriesSize + texts.size());
        memcpy(putList.data(), &head, sizeof(head));
        memcpy(putList.data() + sizeof(head), entries.data(), entriesSize);
        memcpy(putList.data() + sizeof(head) + entriesSize, texts.data(), texts.size());
    }

    if (!text.empty()) {
        std::stable_sort(list.begin(), list.end(), [](const Listed& a, const Listed& b) { return a.file != b.file ? a.file < b.file : a.function->line < b.function->line; });
        std::ofstream file(text, std::ios::binary);

        for (const Listed& one : list) {
            char numbers[64];
            snprintf(numbers, sizeof(numbers), "%016llX\t%016llX", static_cast<unsigned long long>(HookList::Hash(one.signature)), static_cast<unsigned long long>(pdb.Layout(one.function->type)));
            const char* const state = one.flags & HookList::KEPT ? "kept" : one.flags & HookList::NO_PLACE ? "no place" : one.flags & HookList::COPIED ? "copied" : one.flags & HookList::VARIADIC ? "variadic" : "yes";
            file << one.function->name << '\t' << one.signature << '\t' << state << '\t' << numbers << '\t' << one.file << ':' << one.function->line << '\t' << one.point << '\t' << one.comment << '\n';
        }
    }

    if (!header.empty()) {
        HeaderWriter writer{ pdb, {}, {}, {}, {} };
        std::string bodies;

        for (const std::string& name : Split(structures)) {
            if (const Pdb::Class* one = pdb.ClassNamed(name)) {
                writer.Structure(*one);
            } else {
                broken.push_back("no structure " + name);
            }
        }

        const auto isAlone = [&](const Listed& one) { return same[{ HookList::Hash(one.function->name), HookList::Hash(one.signature) }] == 1; };

        for (const std::string& asked : Split(functions)) {
            const size_t equals = asked.find('=');
            std::string name = asked.substr(equals == std::string::npos ? 0 : equals + 1);
            const size_t open = name.find('(');
            const std::string arguments = open == std::string::npos ? "" : name.substr(open);
            name.resize(std::min(open, name.size()));
            const std::string word = HeaderWriter::Word(equals == std::string::npos ? name.substr(name.find('!') + 1) : asked.substr(0, equals));
            std::string text;
            size_t written = 0;

            for (const Listed& one : list) {
                const bool isNamed = one.function->name == name || inFile(one) == name || (!one.point.empty() && one.point == name);

                if (isNamed && one.signature.find(arguments, one.signature.find(" (") + 1) == one.signature.find(" (") + 1) {
                    text = writer.Function(one, word, !one.point.empty() ? one.point : isAlone(one) ? one.function->name : inFile(one));
                    written++;
                }
            }

            if (written != 1) {
                broken.push_back(asked + (written ? ": several functions, give the start of the arguments" : ": no such function"));
            } else {
                bodies += text;
            }
        }

        std::ofstream file(header, std::ios::binary);
        file << "/* Made by HookList from the program it hooks: do not change. The numbers tell when a function or a structure is another one. */\n#pragma once\n#include <stdint.h>\n\n#define HOOK_SIZE_IS(type, size) typedef char type##_size_is[sizeof(type) == (size) ? 1 : -1]\n\n";

        for (const std::string& name : writer.declared) {
            file << "typedef struct " << name << " " << name << ";\n";
        }

        for (const std::string& name : writer.written) {
            if (!writer.declared.count(name)) {
                file << "typedef struct " << name << " " << name << ";\n";
            }
        }

        file << "\n" << writer.types << bodies;

        for (const std::string& note : writer.notes) {
            printf("  %s\n", note.c_str());
        }
    }

    if (!headers.empty()) {
        // What runs on other threads: the functions named, and all that they call by the way.
        std::map<uint32_t, const Pdb::Function*> starts;

        for (const Pdb::Function& function : pdb.functions) {
            if (function.section && function.section <= image.sections.size()) {
                starts[image.sections[function.section - 1].address + function.offset] = &function;
            }
        }

        std::set<uint32_t> others;
        std::vector<uint32_t> next;
        std::ifstream in(threads);

        for (std::string line; !threads.empty() && std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            if (line.empty() || line[0] == '#') {
                continue;
            }

            const size_t before = next.size();

            // Any function of the program, those no hook can be put on too: what starts a job is made by the compiler.
            for (const Pdb::Function& function : pdb.functions) {
                const std::string path = Forward(function.file);

                if (function.section && function.section <= image.sections.size() && (Fits(function.name, line) || Fits(path.substr(path.rfind('/') + 1) + "!" + function.name, line))) {
                    next.push_back(image.sections[function.section - 1].address + function.offset);
                }
            }

            if (next.size() == before) {
                broken.push_back(threads + " names " + line + ", which is no function of the program");
            }
        }

        if (!threads.empty() && !in.eof()) {
            broken.push_back("cannot read " + threads);
        }

        while (!next.empty()) {
            const uint32_t address = next.back();
            next.pop_back();

            if (const auto function = starts.find(address); function != starts.end() && others.insert(address).second) {
                const std::vector<uint32_t> called = image.Called(address, function->second->size);
                next.insert(next.end(), called.begin(), called.end());
            }
        }

        std::map<std::pair<uint64_t, uint64_t>, uint32_t> sameInFile;

        for (const Listed& one : list) {
            sameInFile[{ HookList::Hash(inFile(one)), HookList::Hash(one.signature) }]++;
        }

        std::vector<HeaderFunction> given;

        for (const Listed& one : list) {
            if ((one.isMarked || marked.empty()) && !(one.flags & (HookList::KEPT | HookList::NO_PLACE | HookList::COPIED | HookList::VARIADIC))) {
                const uint64_t signature = HookList::Hash(one.signature);
                const std::string name = !one.point.empty() ? one.point : same[{ HookList::Hash(one.function->name), signature }] == 1 ? one.function->name : sameInFile[{ HookList::Hash(inFile(one)), signature }] == 1 ? inFile(one) : "";
                given.push_back({ one.function, one.file, name, signature, !one.point.empty(), others.count(one.address) != 0 });
            }
        }

        char part[4];

        for (const uint8_t byte : image.identity) {
            snprintf(part, sizeof(part), "%02X", byte);
            version.program += part;
        }

        version.program += "-" + std::to_string(image.age);
        const HeaderResult result = WriteHeaders(pdb, given, version, headers);

        for (const std::string& one : result.leftOut) {
            printf("  no header: %s\n", one.c_str());
        }

        if (!result.error.empty()) {
            broken.push_back(result.error);
        }

        printf("%zu functions in %zu headers, %zu left out, %zu ways to a base, %zu can run on other threads\n", result.functions, result.files, result.leftOut.size(), result.bases, static_cast<size_t>(std::count_if(given.begin(), given.end(), [](const HeaderFunction& one) { return one.onOtherThreads; })));
    }

    printf("%u functions can be hooked, %u written inline may be copied into some callers, %u kept out on purpose, %u with a varying number of arguments, %u in files without places; %zu points\n", counts[0], counts[1], counts[2], counts[4], counts[3], found.size());

    for (const std::string& reason : broken) {
        fprintf(stderr, "HookList: %s\n", reason.c_str());
    }

    if (!broken.empty() && !isLenient) {
        return 2;
    }

    if (isPut) {
        if (const std::string reason = image.Put(program, putList); !reason.empty()) {
            fprintf(stderr, "HookList: %s: %s\n", program.c_str(), reason.c_str());
            return 1;
        }
    }

    return 0;
}
