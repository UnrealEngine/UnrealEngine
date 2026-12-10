// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Engine/StaticMesh.h"
#include "GroomAsset.h"
#include "GroomAssetCards.h"
#include "GroomAssetMeshes.h"
#include "GroomBuilder.h"
#include "GroomTestUtils.h"
#include "HairStrandsDatas.h"
#include "HairStrandsInterface.h"
#include "RenderUtils.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::Groom::Test
{
	/** Curves of 300 and 4 vertices: the first exceeds HAIR_MAX_NUM_POINT_PER_CURVE (255). */
	static bool BuildTrimmedGroup(FHairDescriptionGroups& Out)
	{
		return FGroomBuilder::BuildHairDescriptionGroups(MakeHairDescription({ 300, 4 }), Out) && Out.HairGroups.Num() == 1;
	}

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

		// Dropped curves still count as source vertices: {4, 1 (dropped), 4} maps the last curve to source vertices 5..8
		TEST_METHOD(DegenerateCurvesPointMapping)
		{
			if (!GetHairStrandsUsesTriangleStrips())
			{
				TestRunner->AddWarning(TEXT("Skipped: 1-vertex curves are only dropped with r.HairStrands.Strands.UseTriangleStrips=1"));
				return;
			}

			FHairDescriptionGroups Groups;
			ASSERT_THAT(IsTrue(FGroomBuilder::BuildHairDescriptionGroups(MakeHairDescription({ 4, 1, 4 }), Groups) && Groups.HairGroups.Num() == 1));
			const TArray<uint32>& Mapping = Groups.HairGroups[0].Strands.StrandsPoints.PointsMapping;
			ASSERT_THAT(AreEqual(Mapping.Num(), 10, TEXT("2 curves of 4 vertices + ending control point")));
			for (uint32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
			{
				ASSERT_THAT(AreEqual(Mapping[5 + VertexIndex], 5u + VertexIndex, TEXT("Last curve maps to its own source vertices")));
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

		/** Group 0 of NumCurves vertical curves of NumVertices (no ending control point, so tips are source vertices), generated guides. */
		bool BuildCurves(int32 NumCurves, int32 NumVertices, TFunctionRef<void(FHairGroupsInterpolation&)> Edit, FHairStrandsDatas& OutStrands, FHairStrandsDatas& OutGuides)
		{
			TArray<int32> Counts;
			Counts.Init(NumVertices, NumCurves);
			FHairDescriptionGroups Groups;
			if (!FGroomBuilder::BuildHairDescriptionGroups(MakeHairDescription(Counts), Groups, false /*bAllowAddEndControlPoint*/) || Groups.HairGroups.Num() != 1)
			{
				return false;
			}
			FHairGroupsInterpolation Settings;
			Settings.InterpolationSettings.GuideType = EGroomGuideType::Generated;
			Edit(Settings);
			FGroomBuilder::BuildData(Groups.HairGroups[0], Settings, OutStrands, OutGuides);
			return true;
		}

		// Points past HAIR_MAX_NUM_POINT_PER_CURVE are dropped and reported; the next curve is intact
		TEST_METHOD(TrimmedPointCurve)
		{
			FHairDescriptionGroups Groups;
			ASSERT_THAT(IsTrue(BuildTrimmedGroup(Groups)));
			const FHairDescriptionGroup& Group = Groups.HairGroups[0];
			ASSERT_THAT(IsTrue((Group.Info.Flags & uint32(EHairGroupInfoFlags::HasTrimmedPoint)) != 0));
			ASSERT_THAT(IsTrue(Group.Strands.HasFlags(EHairStrandsFlags::HasTrimmedPoint)));

			const FHairStrandsRawDatas& Strands = Group.Strands;
			ASSERT_THAT(AreEqual(int32(Strands.GetNumCurves()), 2));
			ASSERT_THAT(AreEqual(int32(Strands.StrandsCurves.CurvesCount[0]), int32(HAIR_MAX_NUM_POINT_PER_CURVE)));
			const int32 Curve1Count = 4 + (GetHairStrandsUsesTriangleStrips() ? 1 : 0);
			ASSERT_THAT(AreEqual(int32(Strands.StrandsCurves.CurvesCount[1]), Curve1Count));
			ASSERT_THAT(AreEqual(int32(Strands.GetNumPoints()), int32(HAIR_MAX_NUM_POINT_PER_CURVE) + Curve1Count));
		}

		TEST_METHOD(CurveDecimationCount)
		{
			// 10 curves: 2.5 truncates to 2 (round/ceil would give 3), 0.5 and 0 clamp to 1
			const TPair<float, int32> Cases[] = { { 1.0f, 10 }, { 0.25f, 2 }, { 0.05f, 1 }, { 0.0f, 1 } };
			for (const TPair<float, int32>& Case : Cases)
			{
				const float Decimation = Case.Key;
				FHairStrandsDatas Strands;
				FHairStrandsDatas Guides;
				ASSERT_THAT(IsTrue(BuildCurves(10, 8, [Decimation](FHairGroupsInterpolation& Settings) { Settings.DecimationSettings.CurveDecimation = Decimation; }, Strands, Guides)));
				ASSERT_THAT(AreEqual(int32(Strands.GetNumCurves()), Case.Value, FString::Printf(TEXT("Curve count at decimation %.2f"), Decimation)));
				for (const uint16 PointCount : Strands.StrandsCurves.CurvesCount)
				{
					ASSERT_THAT(AreEqual(int32(PointCount), 8, TEXT("Curve decimation keeps every point")));
				}
			}
		}

		TEST_METHOD(VertexDecimationKeepsEnds)
		{
			constexpr int32 NumVertices = 32;
			// 3.2 rounds up to 4; 0 clamps to the 2 ends
			const TPair<float, int32> Cases[] = { { 0.5f, 16 }, { 0.1f, 4 }, { 0.0f, 2 } };
			for (const TPair<float, int32>& Case : Cases)
			{
				const float Decimation = Case.Key;
				const int32 Expected = Case.Value;
				FHairStrandsDatas Strands;
				FHairStrandsDatas Guides;
				ASSERT_THAT(IsTrue(BuildCurves(4, NumVertices, [Decimation](FHairGroupsInterpolation& Settings) { Settings.DecimationSettings.VertexDecimation = Decimation; }, Strands, Guides)));
				const TArray<FVector3f>& Positions = Strands.StrandsPoints.PointsPosition;
				for (uint32 CurveIndex = 0, Offset = 0; CurveIndex < Strands.GetNumCurves(); Offset += Strands.StrandsCurves.CurvesCount[CurveIndex++])
				{
					const int32 Count = Strands.StrandsCurves.CurvesCount[CurveIndex];
					ASSERT_THAT(AreEqual(Count, Expected, FString::Printf(TEXT("Point count at decimation %.2f"), Decimation)));
					ASSERT_THAT(IsTrue(Positions.IsValidIndex(Offset + Count - 1)));
					ASSERT_THAT(IsNear(Positions[Offset].Z, 0.0f, 1e-4f, TEXT("Root kept")));
					ASSERT_THAT(IsNear(Positions[Offset + Count - 1].Z, float(NumVertices - 1), 1e-4f, TEXT("Tip kept")));
				}
			}
		}

		// Generated guides go through their own decimation call (GroomBuilder.cpp BuildData): 2.5 truncates to 2, 0 clamps to 1
		TEST_METHOD(GuideDensityCount)
		{
			const TPair<float, int32> Cases[] = { { 0.25f, 2 }, { 0.0f, 1 } };
			for (const TPair<float, int32>& Case : Cases)
			{
				const float Density = Case.Key;
				FHairStrandsDatas Strands;
				FHairStrandsDatas Guides;
				ASSERT_THAT(IsTrue(BuildCurves(10, 8, [Density](FHairGroupsInterpolation& Settings) { Settings.InterpolationSettings.HairToGuideDensity = Density; }, Strands, Guides)));
				ASSERT_THAT(AreEqual(int32(Guides.GetNumCurves()), Case.Value, FString::Printf(TEXT("Guide count at density %.2f"), Density)));
			}
		}

		/**
		 * Three LODs of Type, each with its own source (AddSource), built through the editor path, then LOD 2 and LOD 0 removed as
		 * FGroomRenderingDetails::OnRemoveLODClicked does (sources are not reindexed). PlatformLODs: the built LOD array of Type.
		 */
		template<typename FPlatformLOD>
		void CheckRemoveLODs(UGroomAsset& Groom, EGroomGeometryType Type, TFunctionRef<void(int32)> AddSource, TFunctionRef<const TArray<FPlatformLOD>&()> PlatformLODs)
		{
			TArray<FHairLODSettings>& LODs = Groom.GetHairGroupsLOD()[0].LODs;
			LODs.SetNum(3);
			for (int32 LODIndex = 0; LODIndex < 3; ++LODIndex)
			{
				LODs[LODIndex].GeometryType = Type;
				AddSource(LODIndex);
			}
			FPropertyChangedEvent AddEvent(FindFProperty<FProperty>(FHairGroupsLOD::StaticStruct(), GET_MEMBER_NAME_CHECKED(FHairGroupsLOD, LODs)), EPropertyChangeType::ArrayAdd);
			Groom.PostEditChangeProperty(AddEvent);
			ASSERT_THAT(AreEqual(PlatformLODs().Num(), 3));
			// Unbuilt LODs are always rebuilt: the stale-count path needs built ones
			ASSERT_THAT(IsTrue(PlatformLODs()[0].HasValidData(), TEXT("LOD 0 built")));

			for (const int32 RemovedLOD : { 2, 0 })
			{
				LODs.RemoveAt(RemovedLOD);
				FPropertyChangedEvent RemoveEvent(AddEvent.Property, EPropertyChangeType::ArrayRemove);
				Groom.PostEditChangeProperty(RemoveEvent);
				ASSERT_THAT(AreEqual(PlatformLODs().Num(), LODs.Num(), FString::Printf(TEXT("Platform LOD count after removing LOD %d"), RemovedLOD)));
			}
		}

		// UE-396521 (fixed by UE-384404): when every remaining LOD keeps an unchanged source, HasChanged_Meshes ignored the LOD count drop,
		// leaving the platform LODs at the old count: check in InitMeshesResources. Guards the HasChanged_* count check only.
		TEST_METHOD(RemoveLODWithMeshes)
		{
			if (!IsHairStrandsEnabled(EHairStrandsShaderType::Meshes))
			{
				TestRunner->AddWarning(TEXT("Skipped: meshes disabled by r.HairStrands.Meshes"));
				return;
			}
			const TStrongObjectPtr<UStaticMesh> HairMesh(CreateStaticMesh());
			const TStrongObjectPtr<UGroomAsset> Groom(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			ASSERT_THAT(IsTrue(HairMesh && Groom));
			UGroomAsset* G = Groom.Get();
			CheckRemoveLODs<FHairGroupPlatformData::FMeshes::FLOD>(*G, EGroomGeometryType::Meshes,
				[G, &HairMesh](int32 LODIndex)
				{
					FHairGroupsMeshesSourceDescription& Desc = G->GetHairGroupsMeshes().AddDefaulted_GetRef();
					Desc.GroupIndex = 0;
					Desc.LODIndex = LODIndex;
					Desc.ImportedMesh = HairMesh.Get();
				},
				[G]() -> const TArray<FHairGroupPlatformData::FMeshes::FLOD>& { return G->GetHairGroupsPlatformData()[0].Meshes.LODs; });
		}

		// Cards counterpart: check in InitCardsResources
		TEST_METHOD(RemoveLODWithCards)
		{
			if (!IsHairStrandsEnabled(EHairStrandsShaderType::Cards))
			{
				TestRunner->AddWarning(TEXT("Skipped: cards disabled by r.HairStrands.Cards"));
				return;
			}
			const TStrongObjectPtr<UStaticMesh> CardsMesh(CreateStaticMesh());
			const TStrongObjectPtr<UGroomAsset> Groom(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			ASSERT_THAT(IsTrue(CardsMesh && Groom));
			UGroomAsset* G = Groom.Get();
			CheckRemoveLODs<FHairGroupPlatformData::FCards::FLOD>(*G, EGroomGeometryType::Cards,
				[G, &CardsMesh](int32 LODIndex)
				{
					FHairGroupsCardsSourceDescription& Desc = G->GetHairGroupsCards().AddDefaulted_GetRef();
					Desc.GroupIndex = 0;
					Desc.LODIndex = LODIndex;
					Desc.ImportedMesh = CardsMesh.Get();
				},
				[G]() -> const TArray<FHairGroupPlatformData::FCards::FLOD>& { return G->GetHairGroupsPlatformData()[0].Cards.LODs; });
		}

		/** Group 0 gets LODCount strands LODs, each decimating more than the previous. */
		static void SetDecreasingLODs(UGroomAsset& Groom, int32 LODCount)
		{
			TArray<FHairLODSettings>& LODs = Groom.GetHairGroupsLOD()[0].LODs;
			LODs.SetNum(LODCount);
			for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
			{
				LODs[LODIndex].CurveDecimation = 1.0f - 0.1f * LODIndex;
				LODs[LODIndex].VertexDecimation = 1.0f - 0.1f * LODIndex;
			}
		}

		// UE-416973: only the Details panel caps LODs at MaxLOD (Python/property writes do not). The builder keeps MaxLOD cluster LODs
		// but decimated curves against every LOD: check(LODCount <= FHairClusterInfo::MaxLOD) in DecimateCurveLOD.
		TEST_METHOD(MoreLODsThanClusterMax)
		{
			constexpr int32 MaxLOD = int32(FHairClusterInfo::MaxLOD);
			const FVector2f Salt = MakeDDCSalt();
			const TStrongObjectPtr<UGroomAsset> Groom(CreateGroomAsset(MakeHairDescription({ 8, 8, 8, 8 }, Salt), [](UGroomAsset& G) { SetDecreasingLODs(G, MaxLOD + 1); }));
			const TStrongObjectPtr<UGroomAsset> Reference(CreateGroomAsset(MakeHairDescription({ 8, 8, 8, 8 }, Salt), [](UGroomAsset& G) { SetDecreasingLODs(G, MaxLOD); }));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			ASSERT_THAT(IsNotNull(Reference.Get()));
			ASSERT_THAT(IsTrue(Groom->IsValid()));
			ASSERT_THAT(AreEqual(Groom->GetHairGroupsLOD()[0].LODs.Num(), MaxLOD + 1, TEXT("Authored LODs are kept: cards/meshes LODs past MaxLOD are valid")));

			const TArray<FHairLODInfo>& LODInfos = Groom->GetHairGroupsPlatformData()[0].Strands.ClusterBulkData.Header.LODInfos;
			const TArray<FHairLODInfo>& Expected = Reference->GetHairGroupsPlatformData()[0].Strands.ClusterBulkData.Header.LODInfos;
			ASSERT_THAT(AreEqual(LODInfos.Num(), MaxLOD, TEXT("LODs past MaxLOD are not built")));
			ASSERT_THAT(AreEqual(Expected.Num(), MaxLOD));
			for (int32 LODIndex = 0; LODIndex < MaxLOD; ++LODIndex)
			{
				ASSERT_THAT(AreEqual(LODInfos[LODIndex].CurveCount, Expected[LODIndex].CurveCount, FString::Printf(TEXT("LOD %d curves"), LODIndex)));
				ASSERT_THAT(AreEqual(LODInfos[LODIndex].PointCount, Expected[LODIndex].PointCount, FString::Printf(TEXT("LOD %d points"), LODIndex)));
			}

			// Point culling keeps points whose min LOD >= floor(LOD): unclamped, LOD MaxLOD drops every point
			const FHairStrandsClusterBulkData& Cluster = Groom->GetHairGroupsPlatformData()[0].Strands.ClusterBulkData;
			ASSERT_THAT(IsNear(Cluster.GetClampedLODIndex(float(MaxLOD)), float(MaxLOD - 1), 0.0f));
			ASSERT_THAT(IsNear(Cluster.GetClampedLODIndex(2.5f), 2.5f, 0.0f, TEXT("Built LODs keep their fractional index")));
		}
	};

	TEST_CLASS_WITH_FLAGS(BuildRepro, "Editor.Groom", GroomReproTestFlags)
	{
		// BuildHairDescriptionGroups adds a mapping entry for each trimmed source vertex, so points of later curves read shifted source
		// vertices (PointMapping bulk: deformation, sim cache). Expected values are source vertex indices counting trimmed and dropped
		// vertices, as SourcePointCount does: {300, 4} -> 300 + i, {300, 1 (dropped), 4} -> 301 + i.
		TEST_METHOD(TrimmedPointMapping)
		{
			const TPair<TArray<int32>, uint32> Cases[] = { { { 300, 4 }, 300u }, { { 300, 1, 4 }, 301u } };
			for (const TPair<TArray<int32>, uint32>& Case : Cases)
			{
				FHairDescriptionGroups Groups;
				ASSERT_THAT(IsTrue(FGroomBuilder::BuildHairDescriptionGroups(MakeHairDescription(Case.Key), Groups) && Groups.HairGroups.Num() == 1));
				const FHairStrandsRawDatas& Strands = Groups.HairGroups[0].Strands;
				const TArray<uint32>& Mapping = Strands.StrandsPoints.PointsMapping;
				ASSERT_THAT(AreEqual(Mapping.Num(), int32(Strands.GetNumPoints()), TEXT("One source mapping entry per kept point")));
				for (uint32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
				{
					ASSERT_THAT(AreEqual(Mapping[HAIR_MAX_NUM_POINT_PER_CURVE + VertexIndex], Case.Value + VertexIndex, TEXT("Last curve maps to its own source vertices")));
				}
			}
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
