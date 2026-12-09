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
    @brief SetNeutralJointTranslationsCommand is used to set new translation values to neutral joints.
*/
class DNAC2API_TYPE SetNeutralJointTranslationsCommand : public Command {
public:
    DNAC2API_MEMBER explicit SetNeutralJointTranslationsCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetNeutralJointTranslationsCommand(ConstArrayView<Vector3> translations, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetNeutralJointTranslationsCommand(ConstArrayView<float> xs,
                                                       ConstArrayView<float> ys,
                                                       ConstArrayView<float> zs,
                                                       MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~SetNeutralJointTranslationsCommand();

    SetNeutralJointTranslationsCommand(const SetNeutralJointTranslationsCommand&) = delete;
    SetNeutralJointTranslationsCommand& operator=(const SetNeutralJointTranslationsCommand&) = delete;

    DNAC2API_MEMBER SetNeutralJointTranslationsCommand(SetNeutralJointTranslationsCommand&&);
    DNAC2API_MEMBER SetNeutralJointTranslationsCommand& operator=(SetNeutralJointTranslationsCommand&&);

    /**
        @brief Method for setting the neutral joint translations.
        @param translations
            Translation values for each joint.
    */
    DNAC2API_MEMBER void setTranslations(ConstArrayView<Vector3> translations);

    /**
        @brief Method for setting the neutral joint translations.
        @param xs
            The X translation value for each joint.
        @param ys
            The Y translation value for each joint.
        @param zs
            The Z translation value for each joint.
    */
    DNAC2API_MEMBER void setTranslations(ConstArrayView<float> xs, ConstArrayView<float> ys, ConstArrayView<float> zs);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
