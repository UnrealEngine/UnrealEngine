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
    @brief ClearBlendShapesCommand is used to clear all blend shapes data from a DNA.
    @note This command clears blend shape target deltas and blend shape animation data. By doing so, it transforms the DNA to be
   "joints only".
*/
class DNAC2API_TYPE ClearBlendShapesCommand : public Command {
public:
    DNAC2API_MEMBER explicit ClearBlendShapesCommand(MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~ClearBlendShapesCommand();

    ClearBlendShapesCommand(const ClearBlendShapesCommand&) = delete;
    ClearBlendShapesCommand& operator=(const ClearBlendShapesCommand&) = delete;

    DNAC2API_MEMBER ClearBlendShapesCommand(ClearBlendShapesCommand&&);
    DNAC2API_MEMBER ClearBlendShapesCommand& operator=(ClearBlendShapesCommand&&);

    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
