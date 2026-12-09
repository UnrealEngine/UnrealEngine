// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief RotateCommand is used to rotate neutral joints and vertex positions around given origin.
    @note
        Joint rotations are represented in parent space, so it is enough to rotate only root joints, as that rotation will be
   propagated to the rest of the joints.
    @note
        If the origin is not set, the assumed origin is (0, 0, 0).
*/
class DNAC2API_TYPE RotateCommand : public Command {
public:
    DNAC2API_MEMBER explicit RotateCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER RotateCommand(Vector3 degrees, Vector3 origin, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~RotateCommand();

    RotateCommand(const RotateCommand&) = delete;
    RotateCommand& operator=(const RotateCommand&) = delete;

    DNAC2API_MEMBER RotateCommand(RotateCommand&&);
    DNAC2API_MEMBER RotateCommand& operator=(RotateCommand&&);

    /**
        @brief Method for setting the rotation angles.
        @param degrees
            Rotation angles in degrees.
    */
    DNAC2API_MEMBER void setRotation(Vector3 degrees);

    /**
        @brief Method for setting the rotation origin.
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
