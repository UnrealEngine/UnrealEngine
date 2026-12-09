// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief ScaleCommand is used to scale neutral joints, vertex positions and joint and blendshape deltas by a factor.
    @note
        Only translation attributes of neutral joints and joint deltas are scaled.
*/
class DNAC2API_TYPE ScaleCommand : public Command {
public:
    DNAC2API_MEMBER explicit ScaleCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER ScaleCommand(float scale, Vector3 origin, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~ScaleCommand();

    ScaleCommand(const ScaleCommand&) = delete;
    ScaleCommand& operator=(const ScaleCommand&) = delete;

    DNAC2API_MEMBER ScaleCommand(ScaleCommand&&);
    DNAC2API_MEMBER ScaleCommand& operator=(ScaleCommand&&);

    /**
        @brief Method for setting the scale factor to multiply with.
        @param scale
            Scale factor.
    */
    DNAC2API_MEMBER void setScale(float scale);

    /**
        @brief Method for setting the origin.
        @note The origin is used to properly scale position values (vertex positions and neutral joint translations).
        @param origin
            Origin coordinates.
    */
    DNAC2API_MEMBER void setOrigin(Vector3 origin);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
