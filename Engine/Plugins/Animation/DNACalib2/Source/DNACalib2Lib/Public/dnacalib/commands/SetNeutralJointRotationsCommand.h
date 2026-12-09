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
    @brief SetNeutralJointRotationsCommand is used to set new rotation values to neutral joints.
*/
class DNAC2API_TYPE SetNeutralJointRotationsCommand : public Command {
public:
    DNAC2API_MEMBER explicit SetNeutralJointRotationsCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetNeutralJointRotationsCommand(ConstArrayView<Vector3> rotations, MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER SetNeutralJointRotationsCommand(ConstArrayView<float> xs,
                                                    ConstArrayView<float> ys,
                                                    ConstArrayView<float> zs,
                                                    MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~SetNeutralJointRotationsCommand();

    SetNeutralJointRotationsCommand(const SetNeutralJointRotationsCommand&) = delete;
    SetNeutralJointRotationsCommand& operator=(const SetNeutralJointRotationsCommand&) = delete;

    DNAC2API_MEMBER SetNeutralJointRotationsCommand(SetNeutralJointRotationsCommand&&);
    DNAC2API_MEMBER SetNeutralJointRotationsCommand& operator=(SetNeutralJointRotationsCommand&&);

    /**
        @brief Method for setting the neutral joint rotations.
        @param rotations
            Rotation values for each joint.
    */
    DNAC2API_MEMBER void setRotations(ConstArrayView<Vector3> rotations);

    /**
        @brief Method for setting the neutral joint rotations.
        @param xs
            The X rotation value for each joint.
        @param ys
            The Y rotation value for each joint.
        @param zs
            The Z rotation value for each joint.
    */
    DNAC2API_MEMBER void setRotations(ConstArrayView<float> xs, ConstArrayView<float> ys, ConstArrayView<float> zs);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
