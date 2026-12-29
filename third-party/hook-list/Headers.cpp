#include "Headers.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include "game/extensions/HookListFormat.h"

namespace {
    constexpr size_t LONGEST_WORD = 80;
    constexpr uint64_t LARGEST_INSIDE = 64; // a larger class inside another stays bytes: the header would carry half the client
    constexpr const char* ANONYMOUS = "`anonymous namespace'::";

    std::string Without(std::string text, const std::string& part, const std::string& instead = "") {
        for (size_t at = 0; (at = text.find(part, at)) != std::string::npos; at += instead.size()) {
            text.replace(at, part.size(), instead);
        }

        return text;
    }

    // Takes an argument of a template away wherever it stands: ",std::allocator<...>".
    std::string WithoutArgument(std::string text, const std::string& start) {
        for (size_t at; (at = text.find(start)) != std::string::npos;) {
            size_t end = at + start.size();

            for (int depth = 1; depth && end < text.size(); end++) {
                depth += text[end] == '<' ? 1 : text[end] == '>' ? -1 : 0;
            }

            text.erase(at, end - at);
        }

        return text;
    }

    // A name of the client as one word of C++.
    std::string Word(const std::string& name) {
        std::string plain = Without(Without(Without(name, ANONYMOUS), "std::__1::", "std::"), ",18446744073709551615");

        for (const char* const usual : { ",std::char_traits<", ",std::allocator<", ",std::default_delete<", ",std::hash<", ",std::equal_to<", ",std::less<" }) {
            plain = WithoutArgument(plain, usual);
        }

        plain = Without(Without(plain, "basic_string_view<char", "string_view<"), "basic_string<char", "string<");
        plain = Without(Without(plain, "*", " ptr "), "&", " ref ");
        std::string word;

        for (const char c : plain) {
            if (isalnum(static_cast<uint8_t>(c))) {
                word += c;
            } else if (!word.empty() && word.back() != '_') {
                word += '_';
            }
        }

        while (!word.empty() && word.back() == '_') {
            word.pop_back();
        }

        if (word.empty() || isdigit(static_cast<uint8_t>(word[0]))) {
            word.insert(0, "unnamed_");
        }

        if (word.size() > LONGEST_WORD) {
            char number[20];
            snprintf(number, sizeof(number), "_%08X", static_cast<uint32_t>(HookList::Hash(name)));
            const std::string start = Word(plain.substr(0, plain.find('<')));
            word = start.substr(0, LONGEST_WORD) + number;
        }

        return word;
    }

    // ---- The types

    class Types {
        public:
        const Pdb& pdb;
        std::string scope;               // before each name: "types::", but in the header of the types itself
        std::string refusal;             // why the last type cannot be written
        // The word of a class or an enum, its name in the client, and for an enum the type of its number.
        struct Named {
            std::string name;
            std::string number;

            bool operator==(const Named&) const = default;
        };

        std::map<std::string, Named> words;
        std::set<std::string> whole;     // those written with their fields
        std::string addresses;           // the classes the last function takes or gives by their address, "A, B"
        std::string structures;

        explicit Types(const Pdb& pdb) : pdb(pdb) {}

        // The class of an argument or a result that goes by its address, null for all that is written as it is.
        const Pdb::Class* ByAddress(uint32_t type) {
            const Pdb::Passed passed = this->pdb.PassedOf(type);

            if (passed.isInDoubt) {
                this->refusal = "passes " + passed.one->name + ", which may go by its bytes or by its address";
            }

            return passed.isAddress ? passed.one : nullptr;
        }

        // A type with what is declared of it: "", "name", "*name", "(*name)(int32_t)", "name[4]".
        std::string Write(uint32_t type, std::string declared, bool isConst = false) {
            int kind = 0;
            bool isConstBehind = false;
            const uint32_t to = this->pdb.Pointed(type, kind, isConstBehind);

            if (kind) {
                if (this->pdb.IsFunction(to)) {
                    return this->WriteFunction(to, "(*" + std::string(isConst ? "const " : "") + declared + ")", nullptr);
                }

                const bool isWord = !declared.empty() && (isalnum(static_cast<uint8_t>(declared[0])) || declared[0] == '_' || (declared[0] == '(' && declared[1] == '*'));
                return this->Write(to, "*" + std::string(isConst ? " const" : "") + (isWord || (isConst && !declared.empty()) ? " " : "") + declared, isConstBehind);
            }

            type = this->pdb.WithoutConst(type, isConst);
            uint32_t element = 0;
            uint64_t count = 0;

            if (this->pdb.ArrayOf(type, element, count)) {
                return this->Write(element, (declared[0] == '*' ? "(" + declared + ")" : declared) + "[" + std::to_string(count) + "]", isConst);
            }

            const std::string name = std::string(isConst ? "const " : "") + this->Name(type, !declared.empty() && declared[0] == '*');
            const bool isClose = declared.empty() || declared[0] == '*' || declared[0] == '[' || (declared[0] == '(' && declared[1] != '*');
            return name + (isClose ? "" : " ") + declared;
        }

        // A function, as `declared`: its result and its arguments as the call carries them.
        std::string WriteFunction(uint32_t type, const std::string& declared, const Pdb::Function* named) {
            const Pdb::Signature signature = this->pdb.SignatureOf(type);
            const Pdb::Class* const back = this->ByAddress(signature.result);
            std::vector<std::string> passed;
            const bool hasNames = named && this->HasNames(*named, signature);
            std::set<std::string> taken;
            std::string arguments;

            if (back) {
                passed.push_back(this->Class(back->name));
                arguments = passed.back() + "* result";
                taken.insert("result");
            }

            for (size_t i = 0; i < signature.arguments.size(); i++) {
                const uint32_t argument = signature.arguments[i];
                std::string name = i == 0 && signature.isMember ? (named ? "self" : "") : hasNames ? Word(named->parameters[i].first) : "";

                while (!name.empty() && !taken.insert(name).second) {
                    name += "_";
                }

                arguments += arguments.empty() ? "" : ", ";

                if (const Pdb::Class* const one = this->ByAddress(argument)) {
                    passed.push_back(this->Class(one->name));
                    arguments += passed.back() + "*" + (name.empty() ? "" : " ") + name;
                } else {
                    arguments += this->Write(argument, name);
                }
            }

            if (named) {
                this->addresses.clear();
                std::set<std::string> told;

                for (const std::string& one : passed) {
                    this->addresses += !told.insert(one).second ? "" : (this->addresses.empty() ? "" : ", ") + one;
                }
            }

            if (signature.isVariadic) {
                arguments += arguments.empty() ? "..." : ", ...";
            }

            uint32_t element = 0;
            uint64_t count = 0;

            if (this->pdb.ArrayOf(signature.result, element, count)) {
                this->refusal = "gives a vector register back";
            }

            const std::string whole = declared + "(" + arguments + ")";
            return back ? this->Class(back->name) + "*" + (declared.empty() ? "" : " ") + whole : this->Write(signature.result, whole);
        }

        // For each class that is named, the classes it is made of and where each lies, of all depths. One it has twice, or that lies where only
        // the object itself knows (a virtual base), has no place to give; nor is a class followed of which there are several.
        std::string Bases() {
            std::vector<std::string> next;
            std::set<std::string> met;
            std::string text;
            this->scope = "types::";

            for (const auto& [word, one] : this->words) {
                if (one.number.empty()) {
                    next.push_back(one.name);
                }
            }

            for (size_t i = 0; i < next.size(); i++) {
                const Pdb::Class* const of = this->pdb.ClassNamed(next[i]);

                if (!of || !met.insert(next[i]).second || this->pdb.IsAmbiguous(next[i]) || !next[i].compare(0, 5, "std::")) {
                    continue;
                }

                std::map<std::string, std::vector<uint64_t>> places;
                this->FindBases(*of, 0, places);

                for (const auto& [base, at] : places) {
                    if (at.size() == 1 && base.compare(0, 5, "std::")) {
                        char place[20];
                        snprintf(place, sizeof(place), "0x%llX", static_cast<unsigned long long>(at[0]));
                        text += "    template <> inline constexpr size_t BaseAt<" + this->Class(base) + ", " + this->Class(next[i]) + "> = " + place + ";\n";
                        next.push_back(base);
                        this->bases++;
                    }
                }
            }

            return text;
        }

        size_t bases = 0;

        private:
        void FindBases(const Pdb::Class& of, uint64_t start, std::map<std::string, std::vector<uint64_t>>& places) {
            for (const Pdb::Field& field : of.fields) {
                if (field.isBase) {
                    const std::string name = this->pdb.TypeName(field.type);
                    places[name].push_back(start + field.offset);

                    if (const Pdb::Class* const base = this->pdb.IsAmbiguous(name) ? nullptr : this->pdb.ClassOf(field.type, false)) {
                        this->FindBases(*base, start + field.offset, places);
                    }
                }
            }
        }

        // What the address of a type is a multiple of, when nothing packs it.
        uint64_t Alignment(uint32_t type) {
            uint32_t element = 0;
            uint64_t count = 0;
            bool ignored = false;

            if (this->pdb.ArrayOf(this->pdb.WithoutConst(type, ignored), element, count)) {
                return this->Alignment(element);
            }

            const Pdb::Class* const inside = this->pdb.ClassByValue(type);
            return !inside ? std::max<uint64_t>(this->pdb.TypeSize(type), 1) : this->IsPacked(*inside) ? 1 : this->Alignment(*inside);
        }

        uint64_t Alignment(const Pdb::Class& one) {
            uint64_t most = one.hasVtable ? 8 : 1;

            for (const Pdb::Field& field : one.fields) {
                most = std::max(most, this->Alignment(field.type));
            }

            return most;
        }

        bool IsPacked(const Pdb::Class& one) {
            return one.size % this->Alignment(one) || std::any_of(one.fields.begin(), one.fields.end(), [&](const Pdb::Field& field) { return field.offset % this->Alignment(field.type) != 0; });
        }

        // The parameters are in the .pdb beside the function; they are taken when they are its arguments, one by one.
        bool HasNames(const Pdb::Function& function, const Pdb::Signature& signature) {
            if (function.parameters.size() != signature.arguments.size()) {
                return false;
            }

            for (size_t i = signature.isMember ? 1 : 0; i < signature.arguments.size(); i++) {
                bool ignored = false;

                if (function.parameters[i].first.empty() || this->pdb.TypeName(this->pdb.WithoutConst(function.parameters[i].second, ignored)) != this->pdb.TypeName(this->pdb.WithoutConst(signature.arguments[i], ignored))) {
                    return false;
                }
            }

            return true;
        }

        // Two of one word, or two enums of one name with other numbers, are told apart.
        std::string Class(const std::string& name, const std::string& number = "") {
            const Named named{ name, number };
            std::string word = Word(name);

            for (auto found = this->words.find(word); found != this->words.end() && found->second != named; found = this->words.find(word)) {
                word += "_other";
            }

            this->words.emplace(word, named);
            return this->scope + word;
        }

        // A type that is no pointer, no array and no function. Behind a pointer a class is only named.
        std::string Name(uint32_t type, bool isBehind) {
            uint32_t underlying = 0;

            if (type >= 0x1000 && this->pdb.EnumOf(type, underlying)) {
                return this->Class(this->pdb.TypeName(type), this->Name(underlying, false));
            }

            const std::string name = this->pdb.TypeName(type);

            if (type < 0x1000) {
                static const std::map<std::string, std::string> plain = { { "int", "int32_t" }, { "unsigned int", "uint32_t" }, { "long", "int32_t" }, { "unsigned long", "uint32_t" }, { "long long", "int64_t" },
                    { "unsigned long long", "uint64_t" }, { "short", "int16_t" }, { "unsigned short", "uint16_t" }, { "signed char", "int8_t" }, { "unsigned char", "uint8_t" }, { "std::nullptr_t", "void*" },
                    { "bool", "bool" }, { "char", "char" }, { "wchar_t", "wchar_t" }, { "char8_t", "char8_t" }, { "char16_t", "char16_t" }, { "char32_t", "char32_t" }, { "float", "float" }, { "double", "double" }, { "void", "void" } };
                auto found = plain.find(name);

                if (found == plain.end()) {
                    this->refusal = "passes " + name;
                    return "void";
                }

                return found->second;
            }

            // A pointer to a member; what else has no name has none in the .pdb either.
            if (name.find("::*") != std::string::npos || name[0] == '?') {
                if (!isBehind) {
                    this->refusal = "passes " + name;
                }

                return "void";
            }

            if (const Pdb::Class* const found = isBehind ? nullptr : this->pdb.ClassOf(type, false)) {
                this->Structure(*found);
                return this->Class(found->name);
            }

            if (!isBehind) {
                this->refusal = "passes " + name + ", of which the .pdb has the name alone";
            }

            return this->Class(name);
        }

        void Structure(const Pdb::Class& of) {
            const std::string outer = this->scope;
            this->scope.clear();
            const std::string word = this->Class(of.name);

            if (this->whole.insert(word).second) {
                std::string body;
                std::set<std::string> names;
                uint64_t at = 0;
                int fill = 0;
                this->Fields(of, 0, body, at, names, fill);

                if (at < of.size) {
                    body += "        uint8_t fill" + std::to_string(fill) + "[" + std::to_string(of.size - at) + "];\n";
                }

                const bool isPacked = this->IsPacked(of);
                this->structures += std::string(isPacked ? "\n#pragma pack(push, 1)" : "") + "\n    struct " + word + "\n    {\n" + body + "    };\n" + (isPacked ? "#pragma pack(pop)\n" : "") + "    static_assert(sizeof(" + word + ") == " + std::to_string(of.size) + ");\n";
            }

            this->scope = outer;
        }

        // Every field at its own place, the bytes between them filled. Of the members of a union the largest, of bit fields their whole number.
        void Fields(const Pdb::Class& of, uint64_t start, std::string& out, uint64_t& at, std::set<std::string>& names, int& fill) {
            for (const Pdb::Field& field : of.fields) {
                const uint64_t offset = start + field.offset;

                if (field.isBase) {
                    if (const Pdb::Class* const base = this->pdb.ClassOf(field.type, false)) {
                        this->Fields(*base, offset, out, at, names, fill);
                    }

                    continue;
                }

                const uint64_t size = this->pdb.TypeSize(field.type);

                if (offset < at || !size || this->pdb.IsHidden(of, field)) {
                    continue;
                }

                if (offset > at) {
                    out += "        uint8_t fill" + std::to_string(fill++) + "[" + std::to_string(offset - at) + "];\n";
                }

                std::string name = Word(field.name);

                while (!names.insert(name).second) {
                    name += "_";
                }

                int kind = 0;
                bool isConst = false;
                this->pdb.Pointed(field.type, kind, isConst);
                const Pdb::Class* const inside = kind ? nullptr : this->pdb.ClassOf(field.type, false);
                const bool isBytes = inside && (inside->size > LARGEST_INSIDE || this->pdb.IsAmbiguous(inside->name));
                out += "        " + (isBytes ? "uint8_t " + name + "[" + std::to_string(size) + "]" : this->Write(field.type, name)) + ";\n";
                at = offset + size;
            }
        }
    };

    // ---- The names

    // The parts of a name between its "::", those inside < > left whole.
    std::vector<std::string> Parts(const std::string& name) {
        std::vector<std::string> parts(1);
        int depth = 0;

        for (size_t i = 0; i < name.size(); i++) {
            if (!depth && !name.compare(i, 8, "operator") && parts.back().empty() && i + 8 < name.size() && !isalnum(static_cast<uint8_t>(name[i + 8])) && name[i + 8] != '_') {
                parts.back() = name.substr(i);
                break;
            }

            if (!depth && !name.compare(i, 2, "::")) {
                parts.emplace_back();
                i++;
                continue;
            }

            depth += name[i] == '<' ? 1 : name[i] == '>' ? -1 : 0;
            parts.back() += name[i];
        }

        return parts;
    }

    // The word of an operator: it has no letters of its own.
    std::string Operator(const std::string& symbol) {
        static const std::pair<const char*, const char*> known[] = { { "<<=", "shift_left_assign" }, { ">>=", "shift_right_assign" }, { "<=>", "compare" }, { "()", "call" }, { "[]", "index" }, { "->", "arrow" }, { "==", "equal" },
            { "!=", "not_equal" }, { "<=", "less_or_equal" }, { ">=", "greater_or_equal" }, { "+=", "add_assign" }, { "-=", "subtract_assign" }, { "*=", "multiply_assign" }, { "/=", "divide_assign" }, { "%=", "modulo_assign" },
            { "&=", "and_assign" }, { "|=", "or_assign" }, { "^=", "xor_assign" }, { "<<", "shift_left" }, { ">>", "shift_right" }, { "&&", "both" }, { "||", "either" }, { "++", "increment" }, { "--", "decrement" }, { "=", "assign" },
            { "<", "less" }, { ">", "greater" }, { "+", "add" }, { "-", "subtract" }, { "*", "multiply" }, { "/", "divide" }, { "%", "modulo" }, { "&", "and" }, { "|", "or" }, { "^", "xor" }, { "!", "not" }, { "~", "complement" } };

        for (const auto& [sign, word] : known) {
            if (!symbol.compare(0, strlen(sign), sign)) {
                return word;
            }
        }

        return Word(symbol); // a conversion, new, delete
    }

    std::string Plain(const std::string& part) {
        return part.substr(0, part.find('<'));
    }

    std::string FunctionWord(const std::string& name) {
        const std::vector<std::string> parts = Parts(Without(name, ANONYMOUS));
        const std::string& last = parts.back();
        std::string before;

        for (size_t i = 0; i + 1 < parts.size(); i++) {
            before += (i ? "::" : "") + parts[i];
        }

        const std::string start = before.empty() ? "" : Word(before) + "_";

        if (last[0] == '~') {
            return start + "destructor";
        }

        if (parts.size() > 1 && Plain(last) == Plain(parts[parts.size() - 2])) {
            return start + "constructor";
        }

        if (!last.compare(0, 8, "operator") && last.size() > 8 && !isalnum(static_cast<uint8_t>(last[8])) && last[8] != '_') {
            return start + "operator_" + Operator(last.substr(8 + (last[8] == ' ')));
        }

        const std::string word = Word(before.empty() ? last : before + "::" + last);
        // The members of the struct, and what Types.hpp has.
        return word == "Base" || word == "BaseAt" || word == "Function" || word == "Name" || word == "Signature" || word == "Layout" || word == "types" ? word + "_function" : word;
    }

    struct Written {
        const HeaderFunction* from;
        std::string word;
        std::string file; // of its header, from wxl/hooks, without .hpp
        std::string body;
        std::string addresses;
    };

    using Groups = std::map<std::string, std::vector<Written*>>;

    Groups SameWord(std::vector<Written>& all) {
        Groups groups;

        for (Written& one : all) {
            groups[one.word].push_back(&one);
        }

        std::erase_if(groups, [](const auto& group) { return group.second.size() < 2; });
        return groups;
    }

    // An argument in the name of a function: at `level` 0 its type alone, then with its const, its pointers and its references.
    std::string ArgumentWord(const Pdb& pdb, uint32_t type, int level) {
        int kind = 0;
        bool isConst = false;
        const uint32_t to = pdb.Pointed(type, kind, isConst);

        if (kind) {
            return (level && isConst ? "const_" : "") + ArgumentWord(pdb, to, level) + (!level ? "" : kind == 1 ? "_ptr" : "_ref");
        }

        if (pdb.IsFunction(type)) {
            return "function";
        }

        static const std::map<std::string, std::string> plain = { { "int", "int32" }, { "unsigned int", "uint32" }, { "long", "long" }, { "unsigned long", "ulong" }, { "long long", "int64" }, { "unsigned long long", "uint64" },
            { "short", "int16" }, { "unsigned short", "uint16" }, { "signed char", "int8" }, { "unsigned char", "uint8" } };
        bool ignored = false;
        const std::string name = pdb.TypeName(pdb.WithoutConst(type, ignored));
        auto found = plain.find(name);
        return found == plain.end() ? Word(name) : found->second;
    }

    // Tells functions of one word apart by as few of their first arguments as it takes.
    void TellApart(const Pdb& pdb, const std::vector<Written*>& group) {
        for (int level = 0; level < 3; level++) {
            std::vector<std::vector<std::string>> arguments;
            size_t most = 0;

            for (const Written* const one : group) {
                const Pdb::Signature signature = pdb.SignatureOf(one->from->function->type);
                std::vector<std::string>& words = arguments.emplace_back();
                int kind = 0;
                bool isConst = false;

                if (signature.isMember) {
                    pdb.Pointed(signature.arguments[0], kind, isConst);
                }

                if (level == 2 && isConst) {
                    words.push_back("const");
                }

                for (size_t i = signature.isMember ? 1 : 0; i < signature.arguments.size(); i++) {
                    words.push_back(ArgumentWord(pdb, signature.arguments[i], level));
                }

                most = std::max(most, words.size());
            }

            for (size_t count = 1; count <= most; count++) {
                std::vector<std::string> ends;

                for (const std::vector<std::string>& words : arguments) {
                    std::string& end = ends.emplace_back();

                    for (size_t i = 0; i < std::min(count, words.size()); i++) {
                        end += "_" + words[i];
                    }
                }

                if (std::set<std::string>(ends.begin(), ends.end()).size() == ends.size()) {
                    for (size_t i = 0; i < group.size(); i++) {
                        group[i]->word += ends[i];
                    }

                    return;
                }
            }
        }
    }

    // Whether a function belongs to a class, not only to a namespace.
    bool IsOfClass(const Pdb& pdb, const std::string& name) {
        const std::vector<std::string> parts = Parts(name);
        std::string before;

        for (size_t i = 0; i + 1 < parts.size(); i++) {
            before += (i ? "::" : "") + parts[i];
        }

        return pdb.ClassNamed(before) != nullptr;
    }

    // The header of each source file: its name, and when several files have it, as many of the folders above as tell them all apart.
    // Windows does not tell capitals from small letters, so neither does this.
    std::map<std::string, std::string> HeaderNames(const std::vector<Written>& all) {
        std::map<std::string, std::string> names;

        for (const Written& one : all) {
            names[one.from->file] = "";
        }

        const auto small = [](std::string text) {
            std::transform(text.begin(), text.end(), text.begin(), [](char c) { return static_cast<char>(tolower(static_cast<uint8_t>(c))); });
            return text;
        };

        const auto end = [](const std::string& file, int folders) {
            const std::string path = file.substr(0, file.rfind('.'));
            size_t at = path.rfind('/');

            for (int i = 0; i < folders && at != std::string::npos && at; i++) {
                at = path.rfind('/', at - 1);
            }

            return at == std::string::npos ? path : path.substr(at + 1);
        };

        for (int folders = 0; std::any_of(names.begin(), names.end(), [](const auto& one) { return one.second.empty(); }); folders++) {
            std::map<std::string, int> count = { { "types", 1 }, { "version", 1 } };

            for (const auto& [file, name] : names) {
                count[small(end(file, folders))]++;
            }

            for (auto& [file, name] : names) {
                if (name.empty() && count[small(end(file, folders))] == 1) {
                    name = end(file, folders);
                }
            }
        }

        return names;
    }

    std::string Hex(uint64_t number) {
        char text[20];
        snprintf(text, sizeof(text), "0x%016llX", static_cast<unsigned long long>(number));
        return text;
    }

    bool Save(const std::filesystem::path& path, const std::string& text) {
        std::error_code ignored;
        std::filesystem::create_directories(path.parent_path(), ignored);
        std::ofstream file(path, std::ios::binary);
        file << text;
        file.close();
        return file.good();
    }

    constexpr const char* MADE = "// Made by HookList from the program of the client that Version.h names: do not change.\n";
}

HeaderResult WriteHeaders(const Pdb& pdb, const std::vector<HeaderFunction>& functions, const HeaderVersion& version, const std::string& folder) {
    HeaderResult result;
    Types types(pdb);
    types.scope = "types::";
    std::vector<Written> all;
    const auto leave = [&](const HeaderFunction& one, const std::string& why) { result.leftOut.push_back(one.file + ":" + std::to_string(one.function->line) + ": " + one.function->name + ": " + why); };

    for (const HeaderFunction& one : functions) {
        types.refusal.clear();
        std::string text;

        if (one.function->name.find("lambda") != std::string::npos || pdb.SignatureText(one.function->type).find("<lambda") != std::string::npos) {
            types.refusal = "made for a lambda, its name is a line of the sources";
        } else if (one.name.empty()) {
            types.refusal = "another function has its name, its arguments and the name of its file";
        } else {
            text = types.WriteFunction(one.function->type, "", one.function);
        }

        if (types.refusal.empty()) {
            all.push_back({ &one, FunctionWord(one.function->name), "", text, types.addresses });
        } else {
            leave(one, types.refusal);
        }
    }

    const std::map<std::string, std::string> files = HeaderNames(all);

    for (Written& one : all) {
        one.file = files.at(one.from->file);
    }

    // Functions of one name in several files are told apart by the file, those of one class or one file by their arguments.
    for (const auto& [word, group] : SameWord(all)) {
        const bool isOneFile = std::all_of(group.begin(), group.end(), [&](const Written* one) { return one->file == group[0]->file; });
        const bool isOfClass = std::all_of(group.begin(), group.end(), [&](const Written* one) { return IsOfClass(pdb, one->from->function->name); });

        for (Written* const one : group) {
            one->word = isOneFile || isOfClass ? word : Word(one->file) + "_" + word;
        }
    }

    for (const auto& [word, group] : SameWord(all)) {
        TellApart(pdb, group);
    }

    std::set<const Written*> same;

    for (const auto& [word, group] : SameWord(all)) {
        for (const Written* const one : group) {
            same.insert(one);
            leave(*one->from, "another function would have the same name in the headers, " + word);
        }
    }

    // ---- The files

    const std::filesystem::path hooks = std::filesystem::path(folder) / "wxl" / "hooks";
    std::error_code ignored;
    std::filesystem::remove_all(hooks, ignored);
    std::map<std::string, std::vector<const Written*>> bodies;

    for (const Written& one : all) {
        if (!same.count(&one)) {
            bodies[one.file].push_back(&one);
        }
    }

    bool isSaved = true;

    for (auto& [file, ones] : bodies) {
        std::stable_sort(ones.begin(), ones.end(), [](const Written* a, const Written* b) { return a->from->function->line != b->from->function->line ? a->from->function->line < b->from->function->line : a->word < b->word; });
        std::string text = std::string(MADE) + "#pragma once\n#include <cstdint>\n#include \"wxl/hooks/Types.hpp\"\n\nnamespace wxl::hooks\n{\n";

        for (const Written* const one : ones) {
            const HeaderFunction& from = *one->from;
            text += std::string(one == ones[0] ? "" : "\n") + "    // " + from.file + ". " + (from.isPoint ? "A marked point: kept from one client to the next." : "A name: no promise.") + (from.onOtherThreads ? " Can run on other threads than the main one." : "") +
                    (one->addresses.empty() ? "" : " Takes or gives by address: " + one->addresses + ".") +
                    "\n    struct " + one->word + "\n    {\n        using Function = " + one->body + ";\n        static constexpr const char* Name = \"" + from.name + "\";\n        static constexpr uint64_t Signature = " + Hex(from.signature) +
                    ", Layout = " + Hex(pdb.Layout(from.function->type)) + ";\n    };\n";
        }

        isSaved &= Save(hooks / (file + ".hpp"), text + "}\n");
        result.functions += ones.size();
        result.files++;
    }

    const std::string bases = types.Bases();
    std::string named;

    for (const auto& [word, one] : types.words) {
        named += one.number.empty() ? "    struct " + word + ";\n" : "    using " + word + " = " + one.number + ";\n";
    }

    isSaved &= Save(hooks / "Types.hpp", std::string(MADE) +
        "// The classes of the client: a hook passes their pointers on. A reference is written as a pointer, an enum as its number under its own name,\n"
        "// and a class whose copy or end is code of its own as its address: the function says \"by address\".\n"
        "//\n"
        "// What refuses a hook in another client. Signature, always, is all that the call carries: the types by their names, the size of each enum,\n"
        "// how each class by value goes and, when it goes by its bytes, the types and places of all its fields. Layout is what lies behind the\n"
        "// pointers, those of the classes by address too: the fields of the classes a function names, with their names. It is compared only with\n"
        "// wxl::ReadsFields: ask for it before you read or write a field behind a pointer, or use Base.\n"
        "//\n"
        "// The word of a function is its name. Functions of one name are told apart by their arguments, or by their file: another one of that name in\n"
        "// a later client can give those of today other words. Name and Signature say which one it is.\n"
        "//\n"
        "// \"Can run on other threads than the main one\" comes from the calls in the program, those it seldom makes too. A function without these\n"
        "// words is not known to: that does not mean \"on the main thread only\". Ask GetCurrentThreadId when it matters.\n"
        "#pragma once\n#include <bit>\n#include <cstddef>\n#include <cstdint>\n#include <type_traits>\n\nnamespace wxl::hooks::types\n{\n" + named + types.structures + "}\n\n"
        "namespace wxl::hooks\n{\n"
        "    // Where a class lies in another that is made of it; NO_BASE when it is none, when it is there twice, and for a virtual base.\n"
        "    inline constexpr size_t NO_BASE = ~size_t{ 0 };\n"
        "    template <class To, class From> inline constexpr size_t BaseAt = NO_BASE;\n" + bases +
        "\n    // An object as one of the classes it is made of: Base<types::CLayoutFrame>(frame). The compiler refuses any other. Null stays null.\n"
        "    template <class To, class From> auto Base(From* object)\n    {\n"
        "        using Result = std::conditional_t<std::is_const_v<From>, const To, To>;\n"
        "        constexpr size_t at = BaseAt<std::remove_const_t<To>, std::remove_const_t<From>>;\n"
        "        static_assert(at != NO_BASE, \"Base: the object is not made of this class, or has no fixed place for it\");\n"
        "        return object ? std::bit_cast<Result*>(std::bit_cast<uintptr_t>(object) + at) : nullptr;\n    }\n}\n");
    isSaved &= Save(hooks / "Version.h", std::string(MADE) + "#pragma once\n\n#define WXL_HOOKS_CLIENT \"" + version.client + "\"\n#define WXL_HOOKS_CLIENT_BUILD " + version.build + "\n#define WXL_HOOKS_CLIENT_COMMIT \"" + version.commit +
        "\"\n/* The identity of the program and of its .pdb. */\n#define WXL_HOOKS_PROGRAM \"" + version.program + "\"\n#define WXL_HOOKS_FUNCTIONS " + std::to_string(result.functions) + "\n");

    result.bases = types.bases;

    if (!isSaved) {
        result.error = "cannot write in " + folder;
    }

    return result;
}
