// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/types/Mesh.h"

namespace dnac2 {

class MeshDeformer {
public:
    virtual ~MeshDeformer();
    /**
        @brief Deforms a mesh.
        @param mesh
            Input output parameter. Mesh to deform.
    */
    virtual void deform(Mesh& mesh) const = 0;
    /**
        @brief Applies inverse deformations to already deformed mesh returning it to original state.
        @param mesh
             Input deformed mesh to will be restored to original state.
    */
    virtual void inverseDeform(Mesh& mesh) const = 0;
};

}  // namespace dnac2
