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
    @brief RenameBlendShapeCommand is used to rename a blend shape channel.
*/
class DNAC2API_TYPE RenameBlendShapeCommand : public Command {
public:
    DNAC2API_MEMBER explicit RenameBlendShapeCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameBlendShapeCommand(std::uint16_t blendShapeIndex, const char* newName, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameBlendShapeCommand(const char* oldName, const char* newName, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RenameBlendShapeCommand();

    RenameBlendShapeCommand(const RenameBlendShapeCommand&) = delete;
    RenameBlendShapeCommand& operator=(const RenameBlendShapeCommand&) = delete;

    DNAC2API_MEMBER RenameBlendShapeCommand(RenameBlendShapeCommand&&);
    DNAC2API_MEMBER RenameBlendShapeCommand& operator=(RenameBlendShapeCommand&&);

    /**
        @brief Method for setting a new name for blend shape channel with given index.
        @param blendShapeIndex
            The index of the blend shape channel whose name to change.
        @param newName
            The new name for the blend shape channel.
    */
    DNAC2API_MEMBER void setName(std::uint16_t blendShapeIndex, const char* newName);

    /**
        @brief Method for setting a new name for blend shape channel with given name.
        @note
            The renaming will not happen if there is no blend shape channel with given current name.
        @param oldName
            The current name of the blend shape channel whose name to change.
        @param newName
            The new name for the blend shape channel.
    */
    DNAC2API_MEMBER void setName(const char* oldName, const char* newName);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
