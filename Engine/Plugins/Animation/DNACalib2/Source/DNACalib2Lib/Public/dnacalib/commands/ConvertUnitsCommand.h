// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief ConvertUnitsCommand is used to perform unit conversions over all relevant data in a DNA.
*/
class DNAC2API_TYPE ConvertUnitsCommand : public Command {
public:
    DNAC2API_MEMBER explicit ConvertUnitsCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER explicit ConvertUnitsCommand(TranslationUnit translationUnit,
                                                 RotationUnit rotationUnit,
                                                 MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~ConvertUnitsCommand();

    ConvertUnitsCommand(const ConvertUnitsCommand&) = delete;
    ConvertUnitsCommand& operator=(const ConvertUnitsCommand&) = delete;

    DNAC2API_MEMBER ConvertUnitsCommand(ConvertUnitsCommand&&);
    DNAC2API_MEMBER ConvertUnitsCommand& operator=(ConvertUnitsCommand&&);

    DNAC2API_MEMBER void setTranslationUnit(TranslationUnit translationUnit);
    DNAC2API_MEMBER void setRotationUnit(RotationUnit rotationUnit);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
