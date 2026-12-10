// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/VirtualFileSystem.h"

#include <string>
#include <vector>

namespace llvm::AutoRTFM
{

// FFunctionInfo describes a function
struct FFunctionInfo
{
    // The (mangled) function name.
    std::string Name;
};

// Equality operator for FFunctionInfo
inline bool operator == (const FFunctionInfo& A, const FFunctionInfo& B)
{
    return A.Name == B.Name;
}

// A mapping from an open function to its closed function
struct FExternalMapping
{
    FFunctionInfo Open;
    FFunctionInfo Closed;
    uint16_t File = 0xffff; // Index into FExternalMappings::Files
    uint16_t Line = 0xffff; // 0-based.

    // True iff this is a `disable` entry (an open function with no closed
    // counterpart). Such mappings opt the named function out of AutoRTFM
    // instrumentation entirely.
    bool IsDisable() const { return Closed.Name.empty() && !Open.Name.empty(); }
};

// All parsed mappings.
struct FExternalMappings
{
    std::vector<FExternalMapping> Functions;
    std::vector<std::string> Files;
    // Index from Open.Name to the entry in Functions. Built by
    // ParseExternalMappings once Functions is fully populated so the
    // pointers stored here remain stable.
    llvm::StringMap<const FExternalMapping*> ByOpenName;

    // Returns the mapping whose open function name matches MangledName, or
    // nullptr if no such mapping exists.
    const FExternalMapping* FindByOpenName(llvm::StringRef MangledName) const
    {
        auto It = ByOpenName.find(MangledName);
        return It == ByOpenName.end() ? nullptr : It->second;
    }

    // True iff MangledName matches the open function of a `disable` entry.
    bool IsDisabled(llvm::StringRef MangledName) const
    {
        const FExternalMapping* M = FindByOpenName(MangledName);
        return M && M->IsDisable();
    }
};

// Parses the mapping definition files, returning either a FExternalMappings or an Error.
llvm::Expected<FExternalMappings> ParseExternalMappings(llvm::vfs::FileSystem& VFS, const std::vector<std::string>& Paths);

}  // namespace llvm::AutoRTFM
