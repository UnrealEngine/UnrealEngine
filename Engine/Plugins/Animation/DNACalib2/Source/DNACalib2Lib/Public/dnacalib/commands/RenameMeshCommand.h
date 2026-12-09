// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief RenameMeshCommand is used to rename a mesh.
*/
class DNAC2API_TYPE RenameMeshCommand : public Command {
public:
    DNAC2API_MEMBER explicit RenameMeshCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameMeshCommand(std::uint16_t meshIndex, const char* newName, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameMeshCommand(const char* oldName, const char* newName, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RenameMeshCommand();

    RenameMeshCommand(const RenameMeshCommand&) = delete;
    RenameMeshCommand& operator=(const RenameMeshCommand&) = delete;

    DNAC2API_MEMBER RenameMeshCommand(RenameMeshCommand&&);
    DNAC2API_MEMBER RenameMeshCommand& operator=(RenameMeshCommand&&);

    /**
        @brief Method for setting a new name for mesh with given index.
        @param meshIndex
            The index of the mesh whose name to change.
        @param newName
            The new name for the mesh.
    */
    DNAC2API_MEMBER void setName(std::uint16_t meshIndex, const char* newName);

    /**
        @brief Method for setting a new name for mesh with given name.
        @note
            The renaming will not happen if there is no mesh with given current name.
        @param oldName
            The current name of the mesh whose name to change.
        @param newName
            The new name for the mesh.
    */
    DNAC2API_MEMBER void setName(const char* oldName, const char* newName);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
