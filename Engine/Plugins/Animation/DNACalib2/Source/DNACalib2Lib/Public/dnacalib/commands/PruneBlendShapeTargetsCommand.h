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
    @brief PruneBlendShapeTargetsCommand is used to prune blend shape target deltas whose absolute magnitude is less than or equal
   to the specified threshold.
*/
class DNAC2API_TYPE PruneBlendShapeTargetsCommand : public Command {
public:
    DNAC2API_MEMBER explicit PruneBlendShapeTargetsCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER explicit PruneBlendShapeTargetsCommand(float threshold, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~PruneBlendShapeTargetsCommand();

    PruneBlendShapeTargetsCommand(const PruneBlendShapeTargetsCommand&) = delete;
    PruneBlendShapeTargetsCommand& operator=(const PruneBlendShapeTargetsCommand&) = delete;

    DNAC2API_MEMBER PruneBlendShapeTargetsCommand(PruneBlendShapeTargetsCommand&&);
    DNAC2API_MEMBER PruneBlendShapeTargetsCommand& operator=(PruneBlendShapeTargetsCommand&&);

    /**
        @brief Method for setting the threshold for pruning blend shape target deltas.
        @param threshold
            The threshold to use.
    */
    DNAC2API_MEMBER void setThreshold(float threshold);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
