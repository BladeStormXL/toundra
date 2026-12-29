#pragma once

// Reads what HookList needs of a .pdb: the functions, their types, the places where one was copied into another, their first lines.
// The format is the one LLVM describes in "The PDB File Format".

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class Pdb {
    public:
    struct Function {
        std::string name;
        uint32_t type;
        uint32_t section;
        uint32_t offset;
        uint32_t size;
        std::string file;
        uint32_t line;
        bool isNeverCopied; // the compiler kept it out of its callers: written with the code of the function, after the last step
        std::vector<std::pair<std::string, uint32_t>> parameters; // their names and types, `this` first; a function may lack some
    };

    struct Copy {
        std::string name;
        std::string signature;
        std::string into;
    };

    struct Field {
        std::string name;
        uint32_t type;
        uint32_t offset;
        bool isBase;
        uint32_t bits;     // of a bit field, else 0
        uint32_t firstBit;
    };

    struct Class {
        std::string name;
        uint64_t size = 0;
        bool isUnion = false;
        bool declaresCopy = false; // a copy, a move or a destructor stands in its declaration, be it "= default"
        bool hasVtable = false;
        std::vector<Field> fields;
    };

    struct Signature {
        uint32_t result = 0;
        std::vector<uint32_t> arguments; // `this` first
        bool isMember = false;
        bool isVariadic = false;
    };

    bool Load(const char* path, std::string& error);

    uint8_t identity[16];
    uint32_t age;
    std::vector<Function> functions;
    std::vector<Copy> copies;

    Signature SignatureOf(uint32_t type) const;
    /// "result (argument, argument)", types by their names; `this` is the first argument. Then how each class and each enum by value goes,
    /// which their names do not say: "S (S, E) [S 8 bytes {int 0, int 4}, E 1 byte]", "S (int) [S by address]". Of a class that goes by its
    /// bytes the fields are what the call carries: all of them, in depth, with their places, as a number when they are many. The number of a
    /// signature is made from this text.
    std::string SignatureText(uint32_t type) const;
    std::string TypeName(uint32_t type) const;
    uint64_t TypeSize(uint32_t type) const;
    /// The class behind a type, its const and, when asked, its pointers taken off; null when it is none, or not whole in the program.
    const Class* ClassOf(uint32_t type, bool throughPointers) const;
    const Class* ClassNamed(const std::string& name) const;
    /// What a hook that reads the structures a function names depends on: their sizes and their fields, those of their bases too.
    uint64_t Layout(uint32_t type) const;

    /// The parts of a type, for the header of a modder. Kind of a pointer: 0 not one, 1 pointer, 2 reference.
    uint32_t Pointed(uint32_t type, int& kind, bool& isConst) const;
    bool ArrayOf(uint32_t type, uint32_t& element, uint64_t& count) const;
    bool EnumOf(uint32_t type, uint32_t& underlying) const;
    uint32_t WithoutConst(uint32_t type, bool& isConst) const;
    bool IsFunction(uint32_t type) const;

    /// The class a type is by value: null for a pointer, an array and all that is no class.
    const Class* ClassByValue(uint32_t type) const;
    /// How a type goes into and out of a call. A class goes by its bytes, or by its address when its copy or its end is code of its own; in
    /// doubt it is one of a size a register holds, of which the .pdb does not tell. These are the only rules of it: all that writes a
    /// header or a number asks here.
    struct Passed {
        const Class* one = nullptr; // the class by value, null when it is none
        bool isAddress = false;
        bool isInDoubt = false;
    };
    Passed PassedOf(uint32_t type) const;
    /// Whether the program holds different classes of this name, which the .pdb does not tell apart where they are used.
    bool IsAmbiguous(const std::string& name) const;
    /// Whether a larger member of a union stands in the place of this field: the header shows that one.
    bool IsHidden(const Class& of, const Field& field) const;

    private:
    // Plain: nothing but its bytes. Own: its copy or its end is code of its own. Unsure: its declaration names them, and the .pdb does not
    // tell whether it says "= default".
    enum class Passing { Plain, Own, Unsure };
    Passing PassingOf(const Class& one) const;
    mutable std::unordered_map<const Class*, Passing> m_passings;
    mutable std::unordered_map<uint32_t, std::string> m_signatures;
    mutable std::set<const Class*> m_open; // those whose fields are being written: a pointer to a function in one may name it again
    std::string FieldsText(const Class& one, uint64_t start) const;
    uint64_t FieldsHash(const Class& one, uint64_t hash) const;

    struct Record {
        uint16_t kind;
        std::span<const uint8_t> data;
    };

    std::vector<std::vector<uint8_t>> m_streams;
    std::vector<Record> m_types;
    std::vector<Record> m_ids;
    std::unordered_map<std::string, uint32_t> m_whole;
    std::unordered_map<std::string, std::vector<uint32_t>> m_ambiguous; // each form of a class of which there are several
    mutable std::map<uint32_t, Class> m_classes;

    const Record* Type(uint32_t index) const;
    const Record* Id(uint32_t index) const;
    uint32_t Whole(uint32_t index) const;
    void ReadFields(uint32_t list, Class& out) const;
    bool IsCopy(const std::string& method, uint32_t type, const Class& of) const;
    std::string IdName(uint32_t index, uint32_t& type) const;
    void ReadModule(std::span<const uint8_t> stream, uint32_t symbolsSize, uint32_t oldLinesSize, uint32_t linesSize, std::span<const uint8_t> names);
};
