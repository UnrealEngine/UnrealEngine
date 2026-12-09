// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac {

class DNACalibDNAReader;

/**
    @brief RemoveMeshCommand is used to remove meshes.
*/
class DNACAPI_TYPE RemoveMeshCommand : public Command {
public:
    DNACAPI_MEMBER explicit RemoveMeshCommand(MemoryResource* memRes = nullptr);
    DNACAPI_MEMBER RemoveMeshCommand(std::uint16_t meshIndex, MemoryResource* memRes = nullptr);
    DNACAPI_MEMBER RemoveMeshCommand(ConstArrayView<std::uint16_t> meshIndices, MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER ~RemoveMeshCommand();

    RemoveMeshCommand(const RemoveMeshCommand&) = delete;
    RemoveMeshCommand& operator=(const RemoveMeshCommand&) = delete;

    DNACAPI_MEMBER RemoveMeshCommand(RemoveMeshCommand&&);
    DNACAPI_MEMBER RemoveMeshCommand& operator=(RemoveMeshCommand&&);

    /**
        @brief Method for setting the index of the mesh to remove.
        @param meshIndex
            The index of the mesh.
    */
    DNACAPI_MEMBER void setMeshIndex(std::uint16_t meshIndex);
    /**
        @brief Method for setting the indices of meshes to remove.
        @param meshIndices
            The mesh indices.
        @note Call to either setter overwrites previous setter calls. When running the command, the last set mesh(es) will be
       removed.
    */
    DNACAPI_MEMBER void setMeshIndices(ConstArrayView<std::uint16_t> meshIndices);

    DNACAPI_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac
