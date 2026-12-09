// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac {

class DNACalibDNAReader;

/**
    @brief ConvertUnitsCommand is used to perform unit conversions over all relevant data in a DNA.
*/
class DNACAPI_TYPE ConvertUnitsCommand : public Command {
public:
    DNACAPI_MEMBER explicit ConvertUnitsCommand(MemoryResource* memRes = nullptr);
    DNACAPI_MEMBER explicit ConvertUnitsCommand(TranslationUnit translationUnit,
                                                RotationUnit rotationUnit,
                                                MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER ~ConvertUnitsCommand();

    ConvertUnitsCommand(const ConvertUnitsCommand&) = delete;
    ConvertUnitsCommand& operator=(const ConvertUnitsCommand&) = delete;

    DNACAPI_MEMBER ConvertUnitsCommand(ConvertUnitsCommand&&);
    DNACAPI_MEMBER ConvertUnitsCommand& operator=(ConvertUnitsCommand&&);

    DNACAPI_MEMBER void setTranslationUnit(TranslationUnit translationUnit);
    DNACAPI_MEMBER void setRotationUnit(RotationUnit rotationUnit);
    DNACAPI_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac
