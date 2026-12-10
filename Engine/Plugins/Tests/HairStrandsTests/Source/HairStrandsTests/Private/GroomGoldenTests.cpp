// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomBuilder.h"
#include "GroomEdit.h"
#include "GroomGolden.h"
#include "GroomTestUtils.h"
#include "HairAttributes.h"
#include "Tests/GroomGoldenTestHooks.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

namespace UE::Groom::Test
{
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

		TEST_METHOD(PrecomputedWeights)
		{
			Check(TEXT("PrecomputedWeights"), CreateGroomAsset(MakeAttributeHairDescription(true)));
		}

		// 1587 curves, 14283 points: 2 chunks of curve (1024) and point (8192) attributes; odd last chunks misalign 1- and 2-byte attributes
		TEST_METHOD(ChunkedAttributes)
		{
			Check(TEXT("ChunkedAttributes"), CreateGroomAsset(MakeAttributeHairDescription(false, 46)));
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

	TEST_CLASS_WITH_FLAGS(Interpolation, "Editor.Groom", GroomTestFlags)
	{
		// Selection edge cases are covered by SelectImportedGuides below; this checks the built interpolation data end to end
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
				const int32 StrandID = Curves.StrandIDs[CurveIndex];
				AttributeGroom::GetAuthoredGuides(StrandID, AuthoredGuides[0], AuthoredGuides[1], Weight1);
				FVector2f Expected(1.0f - Weight1, Weight1);
				if (Weight1 > 0.5f)
				{
					// Slots are ordered by decreasing weight
					Swap(AuthoredGuides[0], AuthoredGuides[1]);
					Expected = FVector2f(Weight1, 1.0f - Weight1);
				}
				ASSERT_THAT(IsTrue(Interpolation.CurveSimWeights[CurveIndex].Equals(Expected, 1e-4f), FString::Printf(TEXT("Curve %d weights"), CurveIndex)));
				for (int32 GuideIndex = 0; GuideIndex < 2; ++GuideIndex)
				{
					const int32 SimCurveIndex = Interpolation.CurveSimIndices[CurveIndex][GuideIndex];
					ASSERT_THAT(IsTrue(Guides.CurvesOffset.IsValidIndex(SimCurveIndex) && Guides.StrandIDs.IsValidIndex(SimCurveIndex), FString::Printf(TEXT("Curve %d guide index"), CurveIndex)));
					ASSERT_THAT(AreEqual(Guides.StrandIDs[SimCurveIndex], AuthoredGuides[GuideIndex], FString::Printf(TEXT("Curve %d guide %d ID"), CurveIndex, GuideIndex)));
					ASSERT_THAT(AreEqual(Interpolation.CurveSimRootPointIndex[CurveIndex][GuideIndex], int32(Guides.CurvesOffset[SimCurveIndex]), FString::Printf(TEXT("Curve %d root point"), CurveIndex)));
					// Segment start local to the guide (the runtime adds the root point index), so its end point stays in the guide
					for (uint32 PointIndex = Curves.CurvesOffset[CurveIndex]; PointIndex < Curves.CurvesOffset[CurveIndex] + Curves.CurvesCount[CurveIndex]; ++PointIndex)
					{
						const int32 SimPointIndex = Interpolation.PointSimIndices[PointIndex][GuideIndex];
						ASSERT_THAT(IsTrue(SimPointIndex >= 0 && SimPointIndex + 1 < int32(Guides.CurvesCount[SimCurveIndex]), FString::Printf(TEXT("Point %u guide %d index"), PointIndex, GuideIndex)));
					}
				}
			}
		}

		/** Sim curves 0..3 with imported IDs 10..13; curve 2 has 1 point. */
		static FHairStrandsCurves MakeSelectionGuides(uint16 FirstCurvePointCount = 4)
		{
			FHairStrandsCurves Guides;
			Guides.CurvesCount = { FirstCurvePointCount, 4, 1, 4 };
			for (int32 Index = 0; Index < Guides.CurvesCount.Num(); ++Index)
			{
				Guides.GroomIDToIndex.Add(10 + Index, Index);
			}
			return Guides;
		}

		void CheckSelection(const TCHAR* Name, const FHairStrandsCurves& Guides, const FIntVector& IDs, const FVector3f& Weights, const int32 (&ExpectedIndices)[2], const FVector2f& ExpectedWeights, const bool (&bExpectedUsed)[2])
		{
			const UE::Groom::Private::FImportedGuideSelection Selection = UE::Groom::Private::SelectImportedGuides(IDs, Weights, Guides);
			for (int32 Slot = 0; Slot < 2; ++Slot)
			{
				ASSERT_THAT(AreEqual(Selection.SimCurveIndices[Slot], ExpectedIndices[Slot], FString::Printf(TEXT("%s: slot %d guide"), Name, Slot)));
				ASSERT_THAT(IsNear(ExpectedWeights[Slot], Selection.Weights[Slot], 1e-6f, *FString::Printf(TEXT("%s: slot %d weight"), Name, Slot)));
				ASSERT_THAT(AreEqual(Selection.bUsed[Slot], bExpectedUsed[Slot], FString::Printf(TEXT("%s: slot %d used"), Name, Slot)));
			}
		}

		TEST_METHOD(SelectImportedGuides)
		{
			constexpr int32 Unknown = 99;
			const float NaN = std::numeric_limits<float>::quiet_NaN();
			const FHairStrandsCurves Guides = MakeSelectionGuides();
			CheckSelection(TEXT("Heaviest first"), Guides, { 10, 11, 13 }, { 0.25f, 0.75f, 0.0f }, { 1, 0 }, { 0.75f, 0.25f }, { true, true });
			CheckSelection(TEXT("Third guide heaviest"), Guides, { 10, 11, 13 }, { 0.1f, 0.2f, 0.7f }, { 3, 1 }, { 0.7f / 0.9f, 0.2f / 0.9f }, { true, true });
			CheckSelection(TEXT("Duplicates merged"), Guides, { 10, 11, 10 }, { 0.3f, 0.3f, 0.4f }, { 0, 1 }, { 0.7f, 0.3f }, { true, true });
			CheckSelection(TEXT("Unknown first guide"), Guides, { Unknown, 11, Unknown }, { 0.5f, 0.5f, 0.0f }, { 1, 0 }, { 1.0f, 0.0f }, { true, false });
			CheckSelection(TEXT("Single point guide"), Guides, { 12, 11, Unknown }, { 0.9f, 0.1f, 0.0f }, { 1, 0 }, { 1.0f, 0.0f }, { true, false });
			CheckSelection(TEXT("Zero weights"), Guides, { 10, 11, Unknown }, { 0.0f, 0.0f, 0.0f }, { 0, 1 }, { 0.5f, 0.5f }, { true, true });
			CheckSelection(TEXT("Non-finite and negative weights"), Guides, { 10, 11, 13 }, { NaN, -1.0f, 0.5f }, { 3, 0 }, { 1.0f, 0.0f }, { true, true });
			CheckSelection(TEXT("No guide found"), Guides, { Unknown, Unknown, 12 }, { 1.0f, 1.0f, 1.0f }, { 0, 0 }, { 0.5f, 0.5f }, { true, true });
			CheckSelection(TEXT("No guide found, first guide has 1 point"), MakeSelectionGuides(1), { Unknown, Unknown, 12 }, { 1.0f, 1.0f, 1.0f }, { 1, 1 }, { 0.5f, 0.5f }, { true, true });

			FHairStrandsCurves SinglePointGuides = MakeSelectionGuides(1);
			SinglePointGuides.CurvesCount = { 1, 1, 1, 1 };
			CheckSelection(TEXT("No guide with a segment"), SinglePointGuides, { 10, 11, 12 }, { 1.0f, 1.0f, 1.0f }, { 0, 0 }, { 0.5f, 0.5f }, { false, false });
		}

		// The editable groom feeds the guide weights back to the hair description on edit
		TEST_METHOD(EditableGroomKeepsPrecomputedWeights)
		{
			const TStrongObjectPtr<UGroomAsset> Groom(CreateGroomAsset(MakeAttributeHairDescription(true)));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			FEditableGroom Editable;
			ConvertFromGroomAsset(Groom.Get(), &Editable, false /*bAllowCurveReordering*/, false /*bApplyDecimation*/, false /*bAllowAddEndControlPoint*/);
			ASSERT_THAT(AreEqual(Editable.Groups.Num(), 1));
			ASSERT_THAT(IsFalse(Editable.Groups[0].Strands.IsEmpty()));
			for (const FEditableHairStrand& Strand : Editable.Groups[0].Strands)
			{
				ASSERT_THAT(IsTrue(Strand.bHasStrandID && Strand.bHasClosestGuide));
				int32 Guide0 = 0;
				int32 Guide1 = 0;
				float Weight1 = 0.0f;
				AttributeGroom::GetAuthoredGuides(int32(Strand.StrandID), Guide0, Guide1, Weight1);
				const FVector3f Weights(Strand.GuideWeights[0], Strand.GuideWeights[1], Strand.GuideWeights[2]);
				ASSERT_THAT(IsTrue(Weights.Equals(FVector3f(1.0f - Weight1, Weight1, 0.0f), 1e-5f), FString::Printf(TEXT("Strand %u guide weights"), Strand.StrandID)));
			}
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
