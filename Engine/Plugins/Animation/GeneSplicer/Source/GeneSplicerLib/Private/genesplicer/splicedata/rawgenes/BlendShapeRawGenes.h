// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/TypeDefs.h"
#include "genesplicer/dna/Aliases.h"
#include "genesplicer/splicedata/genepool/GenePoolInterface.h"
#include "genesplicer/types/VariableWidthMatrix.h"

#include <cstdint>

namespace gs4 {

class BlendShapeRawGenes {
public:
    explicit BlendShapeRawGenes(MemoryResource* memRes);

    void set(const Reader* dna);
    // Takes the pool where JointBehaviorRawGenes takes its matrices: which meshes merge is the pairing's to say.
    void accustomize(const GenePoolInterface* genePool);

    const VariableWidthMatrix<RawBlendShapeTarget>& getBlendShapeTargets() const;

private:
    MemoryResource* memRes;
    VariableWidthMatrix<RawBlendShapeTarget> blendShapeTargets;
};

}  // namespace gs4
