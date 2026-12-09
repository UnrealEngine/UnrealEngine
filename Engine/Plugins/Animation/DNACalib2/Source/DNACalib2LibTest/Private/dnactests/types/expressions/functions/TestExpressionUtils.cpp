// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"

#include "dnacalib/types/expressions/ExpressionUtils.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

TEST(TestExpressionUtils, FindMeshPosition) {
    dnac2::DefaultMemoryResource memRes;
    dnac2::RawExpression expression{&memRes};
    expression.meshIndices = {0u, 3u, 1u};

    ASSERT_EQ(dnac2::findMeshPosition(expression, 0u), 0u);
    ASSERT_EQ(dnac2::findMeshPosition(expression, 3u), 1u);
    ASSERT_EQ(dnac2::findMeshPosition(expression, 1u), 2u);
}

TEST(TestExpressionUtils, IsDeformationTypeOnly) {
    dnac2::DefaultMemoryResource memRes;
    dnac2::RawExpression expression{&memRes};
    expression.meshIndices = {0u, 3u, 1u};
    expression.deformationTypes = {dnac2::DeformationType::BlendShapesOnly,
                                   dnac2::DeformationType::BlendShapesOnly,
                                   dnac2::DeformationType::BlendShapesOnly};

    ASSERT_TRUE(dnac2::isDeformationTypeOnly(expression, dnac2::DeformationType::BlendShapesOnly));
}

TEST(TestExpressionUtils, IsDeformationTypeOnlyNoMeshes) {
    dnac2::DefaultMemoryResource memRes;
    dnac2::RawExpression expression{&memRes};
    ASSERT_FALSE(dnac2::isDeformationTypeOnly(expression, dnac2::DeformationType::BlendShapesOnly));
}

}  // namespace dnac2
