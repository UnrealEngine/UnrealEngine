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
    @brief RenameJointCommand is used to rename a joint.
*/
class DNAC2API_TYPE RenameJointCommand : public Command {
public:
    DNAC2API_MEMBER explicit RenameJointCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameJointCommand(std::uint16_t jointIndex, const char* newName, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RenameJointCommand(const char* oldName, const char* newName, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RenameJointCommand();

    RenameJointCommand(const RenameJointCommand&) = delete;
    RenameJointCommand& operator=(const RenameJointCommand&) = delete;

    DNAC2API_MEMBER RenameJointCommand(RenameJointCommand&&);
    DNAC2API_MEMBER RenameJointCommand& operator=(RenameJointCommand&&);

    /**
        @brief Method for setting a new name for joint with given index.
        @param jointIndex
            The index of the joint whose name to change.
        @param newName
            The new name for the joint.
    */
    DNAC2API_MEMBER void setName(std::uint16_t jointIndex, const char* newName);

    /**
        @brief Method for setting a new name for joint with given name.
        @note
            The renaming will not happen if there is no joint with given current name.
        @param oldName
            The current name of the joint whose name to change.
        @param newName
            The new name for the joint.
    */
    DNAC2API_MEMBER void setName(const char* oldName, const char* newName);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
