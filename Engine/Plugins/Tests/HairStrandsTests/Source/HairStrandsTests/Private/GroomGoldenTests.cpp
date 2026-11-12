// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomGolden.h"
#include "GroomTestUtils.h"
#include "HairAttributes.h"
#include "Tests/GroomGoldenTestHooks.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Groom::Test
{
	namespace AttributeGroom
	{
		constexpr int32 GridSize = 16;
		constexpr int32 NumVertices = 8;
		constexpr int32 GuideStep = 4;

		/** Precomputed closest guides (strand IDs) and weight of the second one, authored for strand StrandID. */
		static void GetAuthoredGuides(int32 StrandID, int32& OutGuide0, int32& OutGuide1, float& OutWeight1)
		{
			OutGuide0 = StrandID - StrandID % GuideStep;
			OutGuide1 = (OutGuide0 + GuideStep) % (GridSize * GridSize);
			OutWeight1 = float(StrandID % GuideStep) / GuideStep;
		}
	}

	/** 16x16 curves of 8 vertices; every 4th curve is a guide. Optional precomputed closest guides/weights reference guide strand IDs. */
	static FHairDescription MakeAttributeHairDescription(bool bPrecomputedWeights)
	{
		using namespace AttributeGroom;
		FHairDescription HairDescription;
		for (int32 CurveIndex = 0; CurveIndex < GridSize * GridSize; ++CurveIndex)
		{
			const int32 X = CurveIndex % GridSize;
			const int32 Y = CurveIndex / GridSize;
			const bool bGuide = CurveIndex % GuideStep == 0;
			const FStrandID StrandID = HairDescription.AddStrand();
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::VertexCount, NumVertices);
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::Width, 0.01f + 0.001f * float(X));
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::ID, CurveIndex);
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::Guide, bGuide ? 1 : 0);
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::ClumpID, CurveIndex / 8);
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::RootUV, FVector2f(float(X) / GridSize, float(Y) / GridSize));
			if (bPrecomputedWeights)
			{
				int32 Guide0 = 0;
				int32 Guide1 = 0;
				float Weight1 = 0.0f;
				GetAuthoredGuides(CurveIndex, Guide0, Guide1, Weight1);
				SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::ClosestGuides, FVector3f(float(Guide0), float(Guide1), float(Guide0)));
				SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::GuideWeights, FVector3f(1.0f - Weight1, Weight1, 0.0f));
			}
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				const float T = float(VertexIndex) / (NumVertices - 1);
				const FVertexID VertexID = HairDescription.AddVertex();
				SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::Position, FVector3f(float(X) + 0.5f * T * T, float(Y) + 0.25f * FMath::Sin(T * float(X)), 4.0f * T));
				SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::Color, FVector3f(T, float(X) / GridSize, float(Y) / GridSize));
				SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::Roughness, 0.25f + 0.5f * T);
				SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::AO, 1.0f - 0.5f * T);
			}
		}
		return HairDescription;
	}

	/**
	 * Golden characterization: each fixture's in-memory build is summarized and compared to TestData/Golden/<Fixture>.json.
	 * Intended output change: rerun with -GroomUpdateGolden, p4 reconcile TestData/Golden, state why in the CL.
	 */
	TEST_CLASS_WITH_FLAGS(Golden, "Editor.Groom", GroomTestFlags)
	{
		static void SetInterpolation(UGroomAsset& Groom, TFunctionRef<void(FHairGroupsInterpolation&)> Edit)
		{
			for (FHairGroupsInterpolation& Settings : Groom.GetHairGroupsInterpolation())
			{
				Edit(Settings);
			}
		}

		/** Makes the asset build interpolation data, so the asset check also covers it. */
		static void EnableGlobalInterpolation(UGroomAsset& Groom)
		{
			for (FHairGroupsLOD& GroupLOD : Groom.GetHairGroupsLOD())
			{
				for (FHairLODSettings& LOD : GroupLOD.LODs)
				{
					LOD.GlobalInterpolation = EGroomOverrideType::Enable;
				}
			}
		}

		static UGroomAsset* CreateClumpSingle(TFunctionRef<void(FHairGroupsInterpolation&)> Edit, float Scale = 1.0f)
		{
			return CreateGroomAsset(LoadTestAbc(TEXT("clump_single.abc"), Scale), [&Edit](UGroomAsset& Groom)
			{
				EnableGlobalInterpolation(Groom);
				SetInterpolation(Groom, [&Edit](FHairGroupsInterpolation& Settings)
				{
					Settings.InterpolationSettings.GuideType = EGroomGuideType::Generated;
					Settings.InterpolationSettings.HairToGuideDensity = 0.1f;
					Edit(Settings);
				});
			});
		}

		// clump_single is ~1.2 units wide: at that size the sqrt(d^2 + 1) RBF kernel is near constant and the weights blow up
		static constexpr float BindingGroomScale = 20.0f;

		static UGroomBindingAsset* CreateGoldenBinding(UGroomAsset* Groom, bool bRetarget)
		{
			// Curved: a planar mesh makes the RBF affine Z column degenerate. Jittered: on an exactly symmetric grid the furthest-point
			// sampler picks between equidistant vertices by float noise. RBF samples come only from vertices under sim roots, so the grid
			// hugs the scaled clump_single (+-12.4) to make most of the 81 LOD0 vertices eligible for the 32 samples.
			FTestGridMesh Grid;
			Grid.Offset = FVector2f::ZeroVector;
			Grid.Curvature = 0.25f;
			Grid.Extent = 0.7f * BindingGroomScale;
			Grid.Jitter = 0.1f;
			const TStrongObjectPtr<UGroomBindingAsset> Binding(CreateBinding(Groom, CreateSkeletalMesh(2, Grid)));
			if (bRetarget)
			{
				Grid.Offset = FVector2f(0.05f, 0.025f) * BindingGroomScale;
				Binding->SetSourceSkeletalMesh(CreateSkeletalMesh(2, Grid));
			}
			Binding->SetNumInterpolationPoints(32);
			return BuildBinding(Binding.Get()) == EBuildOutcome::Succeeded ? Binding.Get() : nullptr;
		}

		void Check(const TCHAR* Name, UGroomAsset* InGroom, UGroomBindingAsset* Binding = nullptr)
		{
			const TStrongObjectPtr<UGroomAsset> Groom(InGroom);
			ASSERT_THAT(IsNotNull(Groom.Get(), TEXT("Groom built")));
			CheckGolden(*TestRunner, Name, *Groom, Binding);
		}

		TEST_METHOD(CurvesCurved)
		{
			Check(TEXT("CurvesCurved"), CreateGroomAsset(LoadTestAbc(TEXT("curves_curved.abc"))));
		}

		TEST_METHOD(ClumpSingle)
		{
			Check(TEXT("ClumpSingle"), CreateClumpSingle([](FHairGroupsInterpolation&) {}));
		}

		TEST_METHOD(ClumpSingleLODs)
		{
			UGroomAsset* Groom = CreateGroomAsset(LoadTestAbc(TEXT("clump_single.abc")), [](UGroomAsset& Asset)
			{
				for (FHairGroupsLOD& GroupLOD : Asset.GetHairGroupsLOD())
				{
					GroupLOD.LODs.SetNum(3);
					for (int32 LODIndex = 0; LODIndex < 3; ++LODIndex)
					{
						const float Decimation = 1.0f / float(1 << LODIndex);
						GroupLOD.LODs[LODIndex].CurveDecimation = Decimation;
						GroupLOD.LODs[LODIndex].VertexDecimation = Decimation;
						GroupLOD.LODs[LODIndex].ScreenSize = Decimation;
					}
				}
			});
			Check(TEXT("ClumpSingleLODs"), Groom);
		}

		TEST_METHOD(ClumpSingleMediumRandomized)
		{
			Check(TEXT("ClumpSingleMediumRandomized"), CreateClumpSingle([](FHairGroupsInterpolation& Settings)
			{
				Settings.InterpolationSettings.InterpolationQuality = EHairInterpolationQuality::Medium;
				Settings.InterpolationSettings.InterpolationDistance = EHairInterpolationWeight::Distance;
				Settings.InterpolationSettings.bRandomizeGuide = true;
			}));
		}

		TEST_METHOD(ClumpSingleLowUnique)
		{
			Check(TEXT("ClumpSingleLowUnique"), CreateClumpSingle([](FHairGroupsInterpolation& Settings)
			{
				Settings.InterpolationSettings.InterpolationQuality = EHairInterpolationQuality::Low;
				Settings.InterpolationSettings.bUseUniqueGuide = true;
			}));
		}

		TEST_METHOD(ClumpSingleRigged)
		{
			Check(TEXT("ClumpSingleRigged"), CreateClumpSingle([](FHairGroupsInterpolation& Settings)
			{
				Settings.InterpolationSettings.GuideType = EGroomGuideType::Rigged;
				// clump_single has 3 imported guides; rigged guides are picked among them, so ask for fewer
				Settings.InterpolationSettings.RiggedGuideNumCurves = 2;
				Settings.InterpolationSettings.RiggedGuideNumPoints = 4;
			}));
		}

		TEST_METHOD(ClumpSingleDecimated)
		{
			Check(TEXT("ClumpSingleDecimated"), CreateClumpSingle([](FHairGroupsInterpolation& Settings)
			{
				Settings.DecimationSettings.CurveDecimation = 0.5f;
				Settings.DecimationSettings.VertexDecimation = 0.5f;
			}));
		}

		TEST_METHOD(BallFurGroups)
		{
			Check(TEXT("BallFurGroups"), CreateGroomAsset(LoadTestAbc(TEXT("ball_fur_groups.abc"))));
		}

		TEST_METHOD(NamedGroups)
		{
			Check(TEXT("NamedGroups"), CreateGroomAsset(LoadTestAbc(TEXT("SimpleGroupNamingTest.abc"))));
		}

		TEST_METHOD(ProceduralAttributes)
		{
			Check(TEXT("ProceduralAttributes"), CreateGroomAsset(MakeAttributeHairDescription(false)));
		}

		void CheckBinding(const TCHAR* Name, bool bRetarget)
		{
			const TStrongObjectPtr<UGroomAsset> Groom(CreateClumpSingle([](FHairGroupsInterpolation&) {}, BindingGroomScale));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			const TStrongObjectPtr<UGroomBindingAsset> Binding(CreateGoldenBinding(Groom.Get(), bRetarget));
			ASSERT_THAT(IsNotNull(Binding.Get(), TEXT("Binding built")));
			Check(Name, Groom.Get(), Binding.Get());
		}

		TEST_METHOD(SkelBinding)
		{
			CheckBinding(TEXT("SkelBinding"), false);
		}

		TEST_METHOD(RetargetBinding)
		{
			CheckBinding(TEXT("RetargetBinding"), true);
		}
	};

	TEST_CLASS_WITH_FLAGS(InterpolationRepro, "Editor.Groom", GroomReproTestFlags)
	{
		// FillInterpolationData accumulates the uninitialized output weights instead of the imported ones and never sets CurveSimRootPointIndex
		TEST_METHOD(PrecomputedWeightsAreImported)
		{
			UGroomAsset* Groom = CreateGroomAsset(MakeAttributeHairDescription(true));
			ASSERT_THAT(IsNotNull(Groom));
			FGroomGoldenGroupData Data;
			ASSERT_THAT(IsTrue(BuildGroomGoldenData(Groom, 0, Data)));

			// Expectations come from the authored attributes (via the render curve's strand ID), not from the built data under test
			const FHairStrandsCurves& Curves = Data.Strands.StrandsCurves;
			const FHairStrandsCurves& Guides = Data.Guides.StrandsCurves;
			const FHairStrandsInterpolationDatas& Interpolation = Data.Interpolation;
			ASSERT_THAT(AreEqual(Interpolation.CurveSimWeights.Num(), int32(Curves.Num())));
			ASSERT_THAT(AreEqual(Curves.StrandIDs.Num(), int32(Curves.Num())));
			for (int32 CurveIndex = 0; CurveIndex < Interpolation.CurveSimWeights.Num(); ++CurveIndex)
			{
				int32 AuthoredGuides[2] = {};
				float Weight1 = 0.0f;
				AttributeGroom::GetAuthoredGuides(Curves.StrandIDs[CurveIndex], AuthoredGuides[0], AuthoredGuides[1], Weight1);
				const FVector2f Expected(1.0f - Weight1, Weight1);
				ASSERT_THAT(IsTrue(Interpolation.CurveSimWeights[CurveIndex].Equals(Expected, 1e-4f), FString::Printf(TEXT("Curve %d weights"), CurveIndex)));
				for (int32 GuideIndex = 0; GuideIndex < 2; ++GuideIndex)
				{
					const int32 SimCurveIndex = Interpolation.CurveSimIndices[CurveIndex][GuideIndex];
					ASSERT_THAT(IsTrue(Guides.CurvesOffset.IsValidIndex(SimCurveIndex) && Guides.StrandIDs.IsValidIndex(SimCurveIndex), FString::Printf(TEXT("Curve %d guide index"), CurveIndex)));
					ASSERT_THAT(AreEqual(Guides.StrandIDs[SimCurveIndex], AuthoredGuides[GuideIndex], FString::Printf(TEXT("Curve %d guide %d ID"), CurveIndex, GuideIndex)));
					ASSERT_THAT(AreEqual(Interpolation.CurveSimRootPointIndex[CurveIndex][GuideIndex], int32(Guides.CurvesOffset[SimCurveIndex]), FString::Printf(TEXT("Curve %d root point"), CurveIndex)));
				}
			}
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
