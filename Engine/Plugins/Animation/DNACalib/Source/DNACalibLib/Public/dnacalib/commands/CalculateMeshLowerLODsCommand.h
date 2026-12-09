// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac {

class DNACalibDNAReader;

/**
    @brief CalculateMeshLowerLODsCommand is used to recalculate vertex positions for lower LOD meshes of the specified mesh.
    @note
        The calculation is done based on vertex positions of the specified mesh and vertex texture coordinates of its lower LOD
   meshes.
*/
class DNACAPI_TYPE CalculateMeshLowerLODsCommand : public Command {
public:
    DNACAPI_MEMBER explicit CalculateMeshLowerLODsCommand(MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER explicit CalculateMeshLowerLODsCommand(std::uint16_t meshIndex, MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER ~CalculateMeshLowerLODsCommand();

    CalculateMeshLowerLODsCommand(const CalculateMeshLowerLODsCommand&) = delete;
    CalculateMeshLowerLODsCommand& operator=(const CalculateMeshLowerLODsCommand&) = delete;

    DNACAPI_MEMBER CalculateMeshLowerLODsCommand(CalculateMeshLowerLODsCommand&&);
    DNACAPI_MEMBER CalculateMeshLowerLODsCommand& operator=(CalculateMeshLowerLODsCommand&&);

    /**
        @brief Method for setting the index of the mesh to calculate lower LOD meshes from.
        @param meshIndex
            The index of the mesh.
    */
    DNACAPI_MEMBER void setMeshIndex(std::uint16_t meshIndex);

    DNACAPI_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac
