// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "GroomAsset.h"
#include "GroomBuilder.h"
#include "RenderUtils.h"
#include "Tests/GroomTestUtils.h"

namespace UE::Groom::Test
{
	TEST_CLASS_WITH_FLAGS(Build, "Editor.Groom", GroomTestFlags)
	{
		// UE-398099: a 1-vertex curve with an added ending control point hits check(CurveNumVertices >= 2).
		// Policy: such strands are dropped.
		TEST_METHOD(DegenerateCurves)
		{
			ASSERT_THAT(IsTrue(GetHairStrandsUsesTriangleStrips(), TEXT("Repro needs r.HairStrands.Strands.UseTriangleStrips=1")));

			const FHairDescription HairDescription = MakeHairDescription({ 4, 1, 0, 4 });
			FHairDescriptionGroups Groups;
			FGroomBuilder::BuildHairDescriptionGroups(HairDescription, Groups);

			ASSERT_THAT(AreEqual(Groups.HairGroups.Num(), 1));
			ASSERT_THAT(IsTrue((Groups.HairGroups[0].Info.Flags & uint32(EHairGroupInfoFlags::HasInvalidPoint)) != 0, TEXT("Dropped curve is reported")));
			const TArray<uint16>& CurvesCount = Groups.HairGroups[0].Strands.StrandsCurves.CurvesCount;
			ASSERT_THAT(AreEqual(CurvesCount.Num(), 2, TEXT("Curves with fewer than 2 vertices are dropped")));
			for (const uint16 PointCount : CurvesCount)
			{
				ASSERT_THAT(AreEqual(int32(PointCount), 5, TEXT("4 vertices + ending control point")));
			}
		}

		// Zero bounds extent on Y only gives Resolution.Y = 0: Voxels is sized 1 but X coords index past it in VoxelizeCurves
		TEST_METHOD(PlanarCurvesImport)
		{
			UGroomAsset* Groom = CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt(), 0.0f));
			ASSERT_THAT(IsNotNull(Groom));
			ASSERT_THAT(IsTrue(Groom->IsValid()));
		}

		// With every strand dropped the groom has no valid group: import must fail cleanly rather than check in BuildData
		TEST_METHOD(SingleVertexCurvesOnlyImport)
		{
			UGroomAsset* Groom = CreateGroomAsset(MakeHairDescription({ 1, 1, 1 }));
			ASSERT_THAT(IsNull(Groom));
		}

		TEST_METHOD(DegenerateCurvesImport)
		{
			UGroomAsset* Groom = CreateGroomAsset(MakeHairDescription({ 4, 1, 0, 4 }));
			ASSERT_THAT(IsNotNull(Groom));
			ASSERT_THAT(IsTrue(Groom->IsValid()));
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
