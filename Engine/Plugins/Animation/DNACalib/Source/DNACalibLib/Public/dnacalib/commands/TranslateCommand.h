// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac {

class DNACalibDNAReader;

/**
    @brief TranslateCommand is used to translate neutral joints and vertex positions.
    @note
        Joint translations are represented in parent space, so it is enough to translate only root joints, as that translation
   will be propagated to the rest of the joints.
*/
class DNACAPI_TYPE TranslateCommand : public Command {
public:
    DNACAPI_MEMBER explicit TranslateCommand(MemoryResource* memRes = nullptr);
    DNACAPI_MEMBER TranslateCommand(Vector3 translation, MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER ~TranslateCommand();

    TranslateCommand(const TranslateCommand&) = delete;
    TranslateCommand& operator=(const TranslateCommand&) = delete;

    DNACAPI_MEMBER TranslateCommand(TranslateCommand&&);
    DNACAPI_MEMBER TranslateCommand& operator=(TranslateCommand&&);

    /**
        @brief Method for setting the translation vector.
        @param translation
            The translation vector.
    */
    DNACAPI_MEMBER void setTranslation(Vector3 translation);
    DNACAPI_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac
