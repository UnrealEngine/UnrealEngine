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
    @brief RemoveAnimatedMapCommand is used to remove animated maps.
*/
class DNAC2API_TYPE RemoveAnimatedMapCommand : public Command {
public:
    DNAC2API_MEMBER explicit RemoveAnimatedMapCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RemoveAnimatedMapCommand(std::uint16_t animatedMapIndex, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RemoveAnimatedMapCommand(ConstArrayView<std::uint16_t> animatedMapIndices, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RemoveAnimatedMapCommand();

    RemoveAnimatedMapCommand(const RemoveAnimatedMapCommand&) = delete;
    RemoveAnimatedMapCommand& operator=(const RemoveAnimatedMapCommand&) = delete;

    DNAC2API_MEMBER RemoveAnimatedMapCommand(RemoveAnimatedMapCommand&&);
    DNAC2API_MEMBER RemoveAnimatedMapCommand& operator=(RemoveAnimatedMapCommand&&);

    /**
        @brief Method for setting the index of the animated map to remove.
        @param animatedMapIndex
            The index of the animated map.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set animated map(s) will
       be removed.
    */
    DNAC2API_MEMBER void setAnimatedMapIndex(std::uint16_t animatedMapIndex);
    /**
        @brief Method for setting the indices of animated maps to remove.
        @param animatedMapIndices
            The animated map indices.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set animated map(s) will
       be removed.
    */
    DNAC2API_MEMBER void setAnimatedMapIndices(ConstArrayView<std::uint16_t> animatedMapIndices);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
