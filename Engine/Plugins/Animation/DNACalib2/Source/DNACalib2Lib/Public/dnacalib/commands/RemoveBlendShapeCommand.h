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
    @brief RemoveBlendShapeCommand is used to remove blend shapes.
*/
class DNAC2API_TYPE RemoveBlendShapeCommand : public Command {
public:
    DNAC2API_MEMBER explicit RemoveBlendShapeCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RemoveBlendShapeCommand(std::uint16_t blendShapeIndex, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RemoveBlendShapeCommand(ConstArrayView<std::uint16_t> blendShapeIndices, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RemoveBlendShapeCommand();

    RemoveBlendShapeCommand(const RemoveBlendShapeCommand&) = delete;
    RemoveBlendShapeCommand& operator=(const RemoveBlendShapeCommand&) = delete;

    DNAC2API_MEMBER RemoveBlendShapeCommand(RemoveBlendShapeCommand&&);
    DNAC2API_MEMBER RemoveBlendShapeCommand& operator=(RemoveBlendShapeCommand&&);

    /**
        @brief Method for setting the index of the blend shape to remove.
        @param blendShapeIndex
            The index of the blend shape.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set blend shape(s) will
       be removed.
    */
    DNAC2API_MEMBER void setBlendShapeIndex(std::uint16_t blendShapeIndex);
    /**
        @brief Method for setting the indices of blend shapes to remove.
        @param blendShapeIndices
            The blend shape indices.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set blend shape(s) will
       be removed.
    */
    DNAC2API_MEMBER void setBlendShapeIndices(ConstArrayView<std::uint16_t> blendShapeIndices);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
