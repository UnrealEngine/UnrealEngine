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
    @brief RemoveJointAnimationCommand is used to remove joint animation data.
*/
class DNAC2API_TYPE RemoveJointAnimationCommand : public Command {
public:
    DNAC2API_MEMBER explicit RemoveJointAnimationCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RemoveJointAnimationCommand(std::uint16_t jointIndex, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RemoveJointAnimationCommand(ConstArrayView<std::uint16_t> jointIndices, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RemoveJointAnimationCommand();

    RemoveJointAnimationCommand(const RemoveJointAnimationCommand&) = delete;
    RemoveJointAnimationCommand& operator=(const RemoveJointAnimationCommand&) = delete;

    DNAC2API_MEMBER RemoveJointAnimationCommand(RemoveJointAnimationCommand&&);
    DNAC2API_MEMBER RemoveJointAnimationCommand& operator=(RemoveJointAnimationCommand&&);

    /**
        @brief Method for setting the index of a joint whose animation data to remove.
        @param jointIndex
            The index of the joint.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set joint animation(s)
       will be removed.
    */
    DNAC2API_MEMBER void setJointIndex(std::uint16_t jointIndex);
    /**
        @brief Method for setting the indices of joints whose animation data to remove.
        @param jointIndices
            The joint indices.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set joint animation(s)
       will be removed.
    */
    DNAC2API_MEMBER void setJointIndices(ConstArrayView<std::uint16_t> jointIndices);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
