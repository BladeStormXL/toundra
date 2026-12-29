#pragma once

// The headers of the functions that can be hooked, for the extensions written in C++ against WarcraftXL: folder/wxl/hooks holds one for each
// source file of the client, Types.hpp, which they all include, and Version.h, which says the program they were made from.
//
//   struct IsAddOnLoaded
//   {
//       using Function = bool(const char* name);
//       static constexpr const char* Name = "IsAddOnLoaded";
//       static constexpr uint64_t Signature = 0x..., Layout = 0x...;
//   };
//
// What is written there is what the call carries, so that any compiler for x64 Windows makes the same call from it: a member function has its
// object first; a reference is a pointer and an enum its number, under its name; a class goes by its bytes when it is nothing more, and by its address when
// its copy or its end is code of its own, also when it is given back: the caller then says first where. Pdb::PassedOf has the rules.

#include <string>
#include <vector>
#include "Pdb.h"

struct HeaderFunction {
    const Pdb::Function* function;
    std::string file; // from the folder of the sources
    std::string name; // what the client finds it by; empty when that would be several functions
    uint64_t signature;
    bool isPoint;
    bool onOtherThreads;
};

struct HeaderVersion {
    std::string client;
    std::string build;
    std::string commit;
    std::string program; // the identity the linker gave it
};

struct HeaderResult {
    size_t functions = 0;
    size_t files = 0;
    size_t bases = 0;                 // the ways from a class to one it is made of
    std::vector<std::string> leftOut; // each function without a header, and why
    std::string error;                // empty when all is written
};

/// Writes the folder wxl/hooks in `folder`, in place of the one that is there.
HeaderResult WriteHeaders(const Pdb& pdb, const std::vector<HeaderFunction>& functions, const HeaderVersion& version, const std::string& folder);
