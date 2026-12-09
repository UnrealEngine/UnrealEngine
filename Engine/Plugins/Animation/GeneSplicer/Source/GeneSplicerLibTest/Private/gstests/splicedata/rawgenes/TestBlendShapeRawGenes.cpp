// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Assertions.h"
#include "gstests/FixtureReader.h"
#include "gstests/Fixtures.h"
#include "gstests/splicedata/rawgenes/AccustomedArchetypeReader.h"
#include "gstests/splicedata/rawgenes/TestRawGenes.h"

#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/splicedata/rawgenes/BlendShapeRawGenes.h"
#include "genesplicer/types/Aliases.h"

namespace gs4 {

TEST_F(TestRawGenes, BlendShapeRawGenesSet) {
    BlendShapeRawGenes blendShapeRawGenes{&memRes};
    ASSERT_EQ(blendShapeRawGenes.getBlendShapeTargets().size(), 0u);
    blendShapeRawGenes.set(arch.get());
    const auto& blendShapes = blendShapeRawGenes.getBlendShapeTargets();
    assertBlendShapeTargets(blendShapes, rawGenesArch.get());
}

TEST_F(TestRawGenes, BlendShapeRawGenesSetSet) {
    BlendShapeRawGenes blendShapeRawGenes{&memRes};
    ASSERT_EQ(blendShapeRawGenes.getBlendShapeTargets().size(), 0u);
    blendShapeRawGenes.set(dna0.get());
    ASSERT_NE(blendShapeRawGenes.getBlendShapeTargets().size(), 0u);
    blendShapeRawGenes.set(arch.get());
    const auto& blendShapes = blendShapeRawGenes.getBlendShapeTargets();
    assertBlendShapeTargets(blendShapes, rawGenesArch.get());
}

TEST_F(TestRawGenes, BlendShapeRawGenesAccustomize) {
    BlendShapeRawGenes blendShapeRawGenes{&memRes};

    Vector<const Reader*> dnas{dna0.get(), dna1.get()};
    GenePoolImpl genePool{dna0.get(), {dnas.data(), dnas.size()}, gs4::GenePoolMask::All, &memRes};
    blendShapeRawGenes.accustomize(&genePool);
    ASSERT_EQ(blendShapeRawGenes.getBlendShapeTargets().size(), 0u);

    blendShapeRawGenes.set(arch.get());
    blendShapeRawGenes.accustomize(&genePool);

    const auto& blendShapes = blendShapeRawGenes.getBlendShapeTargets();
    assertBlendShapeTargets(blendShapes, accustomedArch.get());
}

}  // namespace gs4
