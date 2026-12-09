// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief CalculateMeshLowerLODsCommand is used to recalculate vertex positions for lower LOD meshes of the specified mesh.
    @note
        The calculation is done based on vertex positions of the specified mesh and vertex texture coordinates of its lower LOD
   meshes.
*/
class DNAC2API_TYPE CalculateMeshLowerLODsCommand : public Command {
public:
    DNAC2API_MEMBER explicit CalculateMeshLowerLODsCommand(MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER explicit CalculateMeshLowerLODsCommand(std::uint16_t meshIndex, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~CalculateMeshLowerLODsCommand();

    CalculateMeshLowerLODsCommand(const CalculateMeshLowerLODsCommand&) = delete;
    CalculateMeshLowerLODsCommand& operator=(const CalculateMeshLowerLODsCommand&) = delete;

    DNAC2API_MEMBER CalculateMeshLowerLODsCommand(CalculateMeshLowerLODsCommand&&);
    DNAC2API_MEMBER CalculateMeshLowerLODsCommand& operator=(CalculateMeshLowerLODsCommand&&);

    /**
        @brief Method for setting the index of the mesh to calculate lower LOD meshes from.
        @param meshIndex
            The index of the mesh.
    */
    DNAC2API_MEMBER void setMeshIndex(std::uint16_t meshIndex);

    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
