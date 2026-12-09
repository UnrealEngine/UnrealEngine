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
    @brief RenameAnimatedMapCommand is used to rename an animated map.
*/
class DNAC2API_TYPE RenameAnimatedMapCommand : public Command {
public:
    DNAC2API_MEMBER explicit RenameAnimatedMapCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameAnimatedMapCommand(std::uint16_t animatedMapIndex,
                                             const char* newName,
                                             MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameAnimatedMapCommand(const char* oldName, const char* newName, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RenameAnimatedMapCommand();

    RenameAnimatedMapCommand(const RenameAnimatedMapCommand&) = delete;
    RenameAnimatedMapCommand& operator=(const RenameAnimatedMapCommand&) = delete;

    DNAC2API_MEMBER RenameAnimatedMapCommand(RenameAnimatedMapCommand&&);
    DNAC2API_MEMBER RenameAnimatedMapCommand& operator=(RenameAnimatedMapCommand&&);

    /**
        @brief Method for setting a new name for animated map with given index.
        @param animatedMapIndex
            The index of the animated map whose name to change.
        @param newName
            The new name for the animated map.
    */
    DNAC2API_MEMBER void setName(std::uint16_t animatedMapIndex, const char* newName);

    /**
        @brief Method for setting a new name for animated map with given name.
        @note
            The renaming will not happen if there is no animated map with given current name.
        @param oldName
            The current name of the animated map whose name to change.
        @param newName
            The new name for the animated map.
    */
    DNAC2API_MEMBER void setName(const char* oldName, const char* newName);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
