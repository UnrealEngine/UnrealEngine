// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "GroomAsset.h"
#include "GroomResources.h"
#include "GroomTestUtils.h"
#include "HairStrandsInterface.h"
#include "Math/RandomStream.h"
#include "Misc/ScopedCVar.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"
#include "Tests/GroomGPUTestHooks.h"
#include "Tests/GroomGoldenTestHooks.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Groom::Test
{
	namespace InterpolationTest
	{
		/** One fp16 step at the magnitude of the largest component. */
		static float GetHalfStep(const FVector3f& Local)
		{
			const float Max = FMath::Max(Local.GetAbsMax(), 1e-4f);
			return FMath::Pow(2.0f, FMath::FloorToFloat(FMath::Log2(Max)) - 10.0f);
		}

		/** Bulk data stores weights and lerps truncated to 8 bits. */
		static constexpr float WeightStep = 1.0f / 255.0f;

		/** One group built in memory (unpacked builder output, as the asset's) and the runtime offsets its rest data is packed against. */
		struct FGroup
		{
			FGroomGoldenGroupData Data;
			FVector3f StrandsOffset = FVector3f::ZeroVector;
			FVector3f GuidesOffset = FVector3f::ZeroVector;
			float GuidesExtent = 0.0f;
			bool bSingleGuideData = false;

			const TArray<FVector3f>& GetRestGuides() const { return Data.Guides.StrandsPoints.PointsPosition; }
			const TArray<FVector3f>& GetRestStrands() const { return Data.Strands.StrandsPoints.PointsPosition; }
		};

		static bool LoadGroup(UGroomAsset& Groom, FGroup& Out)
		{
			const FHairGroupPlatformData& Platform = Groom.GetHairGroupsPlatformData()[0];
			Out.StrandsOffset = FVector3f(Platform.Strands.BulkData.GetPositionOffset());
			Out.GuidesOffset = FVector3f(Platform.Guides.BulkData.GetPositionOffset());
			Out.GuidesExtent = float(Platform.Guides.BulkData.GetBounds().GetExtent().GetMax());
			Out.bSingleGuideData = (Platform.Strands.InterpolationBulkData.Header.Flags & FHairStrandsInterpolationBulkData::DataFlags_HasSingleGuideData) != 0;
			return BuildGroomGoldenData(&Groom, 0, Out.Data)
				&& Out.Data.Strands.GetNumPoints() == Platform.Strands.BulkData.GetNumPoints()
				&& Out.Data.Guides.GetNumPoints() == Platform.Guides.BulkData.GetNumPoints();
		}

		struct FExpected
		{
			FVector3f Position;
			float Tolerance;
		};

		static float GetMaxDeformedGuideHalfStep(const FStrandsInterpolationRun& Run)
		{
			float Out = 0.0f;
			for (const FVector3f& Position : Run.DeformedGuides)
			{
				Out = FMath::Max(Out, GetHalfStep(Position - Run.DeformedGuidesOffset));
			}
			return Out;
		}

		/**
		 * Rigid interpolation (no mesh): rest position plus the weighted, lerped displacement of the guide points.
		 * Tolerance: fp16 storage of rest and deformed positions, 8-bit weights and lerps.
		 */
		static TArray<FExpected> ComputeReference(const FGroup& Group, const FStrandsInterpolationRun& Run, bool bSingleGuidePermutation)
		{
			const FHairStrandsDatas& Strands = Group.Data.Strands;
			const FHairStrandsInterpolationDatas& Interp = Group.Data.Interpolation;
			const TArray<FVector3f>& RestGuides = Group.GetRestGuides();
			const uint32 KCount = bSingleGuidePermutation ? 1u : 2u;
			TArray<FExpected> Out;
			Out.SetNumUninitialized(Strands.GetNumPoints());
			for (uint32 CurveIndex = 0; CurveIndex < Strands.GetNumCurves(); ++CurveIndex)
			{
				const uint32 FirstPoint = Strands.StrandsCurves.CurvesOffset[CurveIndex];
				for (uint32 PointIndex = FirstPoint; PointIndex < FirstPoint + Strands.StrandsCurves.CurvesCount[CurveIndex]; ++PointIndex)
				{
					const FVector3f Rest = Strands.StrandsPoints.PointsPosition[PointIndex];
					FVector3f Position = Rest;
					float Tolerance = GetHalfStep(Rest - Group.StrandsOffset);
					for (uint32 K = 0; K < KCount; ++K)
					{
						const float Weight = bSingleGuidePermutation ? 1.0f : Interp.CurveSimWeights[CurveIndex][K];
						const uint32 FirstGuidePoint = Interp.CurveSimRootPointIndex[CurveIndex][K] + Interp.PointSimIndices[PointIndex][K];
						FVector3f Displacements[2];
						for (uint32 Side = 0; Side < 2; ++Side)
						{
							const uint32 GuidePoint = FirstGuidePoint + Side;
							Displacements[Side] = Run.DeformedGuides[GuidePoint] - RestGuides[GuidePoint];
							Tolerance += GetHalfStep(Run.DeformedGuides[GuidePoint] - Run.DeformedGuidesOffset) + GetHalfStep(RestGuides[GuidePoint] - Group.GuidesOffset);
						}
						Position += FMath::Lerp(Displacements[0], Displacements[1], Interp.PointSimLerps[PointIndex][K]) * Weight;
						Tolerance += FMath::Max(Displacements[0].GetAbsMax(), Displacements[1].GetAbsMax()) * 2.0f * WeightStep;
					}
					Out[PointIndex] = { Position, Tolerance + GetHalfStep(Position - Run.StrandsPositionOffset) };
				}
			}
			return Out;
		}
	}

	/** GPU strands interpolation (HairStrandsInterpolation.usf) against a CPU reference built from the unpacked builder data. Needs a GPU RHI. */
	TEST_CLASS_WITH_FLAGS(GPUInterpolation, "Editor.Groom", GroomTestFlags)
	{
		bool SkipWithoutGPU()
		{
			if (GUsingNullRHI || !IsHairStrandsEnabled(EHairStrandsShaderType::Strands, GMaxRHIShaderPlatform))
			{
				TestRunner->AddWarning(TEXT("Skipped: needs a GPU RHI with hair strands enabled"));
				return true;
			}
			return false;
		}

		/** Global interpolation makes the asset build interpolation data; the test instance itself has no binding. */
		static UGroomAsset* CreateInterpolatedGroom(FHairDescription&& Description, bool bUniqueGuide)
		{
			return CreateGroomAsset(MoveTemp(Description), [bUniqueGuide](UGroomAsset& Asset)
			{
				for (FHairGroupsLOD& GroupLOD : Asset.GetHairGroupsLOD())
				{
					for (FHairLODSettings& LOD : GroupLOD.LODs)
					{
						LOD.GlobalInterpolation = EGroomOverrideType::Enable;
					}
				}
				for (FHairGroupsInterpolation& Settings : Asset.GetHairGroupsInterpolation())
				{
					Settings.InterpolationSettings.bUseUniqueGuide = bUniqueGuide;
				}
			});
		}

		/** Seeded displacement of every guide point, as large as the guides: a wrong guide, vertex or weight shows as many fp16 steps. */
		static TArray<FVector3f> DisplaceGuides(const InterpolationTest::FGroup& Group, int32 Seed, float Scale = 1.0f)
		{
			FRandomStream Random(Seed);
			TArray<FVector3f> Out = Group.GetRestGuides();
			for (FVector3f& Position : Out)
			{
				Position += FVector3f(Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f)) * Group.GuidesExtent * Scale;
			}
			return Out;
		}

		/** Runs the GPU interpolation with Guides, against deformed offsets that differ from the rest ones, as when a mesh moves them. */
		static bool RunInterpolation(UGroomAsset& Groom, const InterpolationTest::FGroup& Group, TArray<FVector3f>&& Guides, FStrandsInterpolationRun& Out)
		{
			const FVector3f Shift = FVector3f(0.5f, -0.25f, 0.125f) * Group.GuidesExtent;
			Out.DeformedGuidesOffset = Group.GuidesOffset + Shift;
			Out.StrandsPositionOffset = Group.StrandsOffset - Shift;
			Out.DeformedGuides = MoveTemp(Guides);
			return RunStrandsInterpolation(&Groom, Out);
		}

		static bool IsSingleGuidePermutation(const InterpolationTest::FGroup& Group)
		{
			// As AddHairStrandsInterpolationPass: single-guide data, or the cvar forcing it (> 0)
			return Group.bSingleGuideData || IConsoleManager::Get().FindConsoleVariable(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"))->GetInt() > 0;
		}

		void CheckPoints(TConstArrayView<FVector3f> Actual, TConstArrayView<InterpolationTest::FExpected> Expected, const TCHAR* Case)
		{
			ASSERT_THAT(AreEqual(Actual.Num(), Expected.Num(), Case));
			int32 NumMismatches = 0;
			for (int32 PointIndex = 0; PointIndex < Expected.Num(); ++PointIndex)
			{
				if (!Actual[PointIndex].Equals(Expected[PointIndex].Position, Expected[PointIndex].Tolerance) && NumMismatches++ < 10)
				{
					TestRunner->AddError(FString::Printf(TEXT("%s: point %d is %s, expected %s"), Case, PointIndex, *Actual[PointIndex].ToString(), *Expected[PointIndex].Position.ToString()));
				}
			}
			ASSERT_THAT(AreEqual(NumMismatches, 0, Case));
		}

		void CheckAgainstReference(UGroomAsset& Groom, const InterpolationTest::FGroup& Group, TArray<FVector3f>&& Guides, const TCHAR* Case)
		{
			FStrandsInterpolationRun Run;
			ASSERT_THAT(IsTrue(RunInterpolation(Groom, Group, MoveTemp(Guides), Run), Case));
			CheckPoints(Run.Strands, InterpolationTest::ComputeReference(Group, Run, IsSingleGuidePermutation(Group)), Case);
		}

		/**
		 * Both interpolation data layouts (authored guides: precomputed 2-guide weights; unique guide: 1 guide, built from authored guide
		 * curves without weights) with both permutations (r.HairStrands.Strands.Interpolation.ForceSingleGuide).
		 */
		void ForEachDataLayoutAndPermutation(TFunctionRef<void(UGroomAsset&, const InterpolationTest::FGroup&, const TCHAR*)> Check)
		{
			for (const bool bUniqueGuide : { false, true })
			{
				const TStrongObjectPtr<UGroomAsset> Groom(CreateInterpolatedGroom(MakeAttributeHairDescription(!bUniqueGuide), bUniqueGuide));
				ASSERT_THAT(IsNotNull(Groom.Get()));
				InterpolationTest::FGroup Group;
				ASSERT_THAT(IsTrue(InterpolationTest::LoadGroup(*Groom, Group)));
				ASSERT_THAT(AreEqual(Group.bSingleGuideData, bUniqueGuide, TEXT("Interpolation data layout")));
				for (const int32 bForceSingleGuide : { 0, 1 })
				{
					FScopedCVar<int32> ForceSingleGuide(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"), bForceSingleGuide, CVarTag);
					ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"), bForceSingleGuide)));
					Check(*Groom, Group, *FString::Printf(TEXT("UniqueGuide=%d ForceSingleGuide=%d"), bUniqueGuide, bForceSingleGuide));
				}
			}
		}

		TEST_METHOD(IdentityMatchesRest)
		{
			if (SkipWithoutGPU()) { return; }
			ForEachDataLayoutAndPermutation([this](UGroomAsset& Groom, const InterpolationTest::FGroup& Group, const TCHAR* Case)
			{
				CheckAgainstReference(Groom, Group, TArray<FVector3f>(Group.GetRestGuides()), Case);
			});
		}

		// Invariant, no reference model: translating every guide by T translates every strand by T
		TEST_METHOD(TranslatedGuidesTranslateStrands)
		{
			if (SkipWithoutGPU()) { return; }
			ForEachDataLayoutAndPermutation([this](UGroomAsset& Groom, const InterpolationTest::FGroup& Group, const TCHAR* Case)
			{
				const FVector3f T = FVector3f(0.3f, -0.7f, 0.5f) * Group.GuidesExtent;
				TArray<FVector3f> Guides = Group.GetRestGuides();
				for (FVector3f& Position : Guides)
				{
					Position += T;
				}
				FStrandsInterpolationRun Run;
				ASSERT_THAT(IsTrue(RunInterpolation(Groom, Group, MoveTemp(Guides), Run), Case));
				TArray<InterpolationTest::FExpected> Expected;
				for (const FVector3f& Rest : Group.GetRestStrands())
				{
					const FVector3f Position = Rest + T;
					// Rest and deformed fp16 storage (strands and guides), 8-bit weights
					const float GuideHalfStep = FMath::Max(InterpolationTest::GetMaxDeformedGuideHalfStep(Run), InterpolationTest::GetHalfStep(FVector3f(Group.GuidesExtent * 2.0f)));
					const float Tolerance = InterpolationTest::GetHalfStep(Position - Run.StrandsPositionOffset) + InterpolationTest::GetHalfStep(Rest - Group.StrandsOffset)
						+ 4.0f * GuideHalfStep + T.GetAbsMax() * 2.0f * InterpolationTest::WeightStep;
					Expected.Add({ Position, Tolerance });
				}
				CheckPoints(Run.Strands, Expected, Case);
			});
		}

		// Invariant, no reference model: doubling the guide displacement doubles the strand displacement (weights cancel out)
		TEST_METHOD(DisplacementIsLinear)
		{
			if (SkipWithoutGPU()) { return; }
			ForEachDataLayoutAndPermutation([this](UGroomAsset& Groom, const InterpolationTest::FGroup& Group, const TCHAR* Case)
			{
				FStrandsInterpolationRun Rest, Once, Twice;
				ASSERT_THAT(IsTrue(RunInterpolation(Groom, Group, TArray<FVector3f>(Group.GetRestGuides()), Rest), Case));
				ASSERT_THAT(IsTrue(RunInterpolation(Groom, Group, DisplaceGuides(Group, 0x11ea, 0.5f), Once), Case));
				ASSERT_THAT(IsTrue(RunInterpolation(Groom, Group, DisplaceGuides(Group, 0x11ea, 1.0f), Twice), Case));
				const float GuideHalfStep = InterpolationTest::GetMaxDeformedGuideHalfStep(Twice);
				TArray<InterpolationTest::FExpected> Expected;
				for (int32 PointIndex = 0; PointIndex < Rest.Strands.Num(); ++PointIndex)
				{
					const FVector3f Position = Rest.Strands[PointIndex] + (Once.Strands[PointIndex] - Rest.Strands[PointIndex]) * 2.0f;
					// fp16 storage of the three outputs (doubled for Once) and of the deformed guides
					const float Tolerance = 4.0f * InterpolationTest::GetHalfStep(Position - Rest.StrandsPositionOffset) + 6.0f * GuideHalfStep;
					Expected.Add({ Position, Tolerance });
				}
				CheckPoints(Twice.Strands, Expected, Case);
			});
		}

		TEST_METHOD(DisplacedGuidesMatchReference)
		{
			if (SkipWithoutGPU()) { return; }
			ForEachDataLayoutAndPermutation([this](UGroomAsset& Groom, const InterpolationTest::FGroup& Group, const TCHAR* Case)
			{
				CheckAgainstReference(Groom, Group, DisplaceGuides(Group, 0x5eed), Case);
			});
		}

		// The kernel is picked per group from MaxPointPerCurve: 4, 8, 16 use the groupshared path (17 curves leave a partial last group),
		// 32 one curve per group, 41 loops twice over a curve. On wave-capable GPUs 32 and 41 run the wave ops variant.
		TEST_METHOD(PointPerCurveKernels)
		{
			if (SkipWithoutGPU()) { return; }
			// Built point count, ending control point (triangle strips) included
			const int32 EndingPoint = GetHairStrandsUsesTriangleStrips() ? 1 : 0;
			for (const uint32 MaxPointPerCurve : { 4u, 8u, 16u, 32u, 41u })
			{
				TArray<int32> VertexCounts;
				VertexCounts.Init(int32(MaxPointPerCurve) - EndingPoint, 17);
				const TStrongObjectPtr<UGroomAsset> Groom(CreateGroomAsset(MakeHairDescription(VertexCounts, MakeDDCSalt()), [](UGroomAsset& Asset)
				{
					for (FHairGroupsLOD& GroupLOD : Asset.GetHairGroupsLOD())
					{
						GroupLOD.LODs[0].GlobalInterpolation = EGroomOverrideType::Enable;
					}
					for (FHairGroupsInterpolation& Settings : Asset.GetHairGroupsInterpolation())
					{
						Settings.InterpolationSettings.GuideType = EGroomGuideType::Generated;
						Settings.InterpolationSettings.HairToGuideDensity = 0.25f;
					}
				}));
				ASSERT_THAT(IsNotNull(Groom.Get()));
				ASSERT_THAT(AreEqual(Groom->GetHairGroupsPlatformData()[0].Strands.BulkData.Header.MaxPointPerCurve, MaxPointPerCurve));
				InterpolationTest::FGroup Group;
				ASSERT_THAT(IsTrue(InterpolationTest::LoadGroup(*Groom, Group)));
				for (const int32 bForceSingleGuide : { 0, 1 })
				{
					FScopedCVar<int32> ForceSingleGuide(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"), bForceSingleGuide, CVarTag);
					ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"), bForceSingleGuide)));
					CheckAgainstReference(*Groom, Group, DisplaceGuides(Group, 0xc0ffee), *FString::Printf(TEXT("MaxPointPerCurve=%u ForceSingleGuide=%d"), MaxPointPerCurve, bForceSingleGuide));
				}
			}
		}

		// Strands whose guides do not include G must not move when only G moves (GPU against GPU, bit exact)
		TEST_METHOD(OneGuideMovesOnlyItsStrands)
		{
			if (SkipWithoutGPU()) { return; }
			const TStrongObjectPtr<UGroomAsset> Groom(CreateInterpolatedGroom(MakeAttributeHairDescription(true), false));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			InterpolationTest::FGroup Group;
			ASSERT_THAT(IsTrue(InterpolationTest::LoadGroup(*Groom, Group)));

			constexpr uint32 MovedGuide = 1;
			const FHairStrandsCurves& GuideCurves = Group.Data.Guides.StrandsCurves;
			const FHairStrandsCurves& Curves = Group.Data.Strands.StrandsCurves;
			const FHairStrandsInterpolationDatas& Interp = Group.Data.Interpolation;
			for (const int32 bForceSingleGuide : { 0, 1 })
			{
				FScopedCVar<int32> ForceSingleGuide(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"), bForceSingleGuide, CVarTag);
				ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Strands.Interpolation.ForceSingleGuide"), bForceSingleGuide)));

				FStrandsInterpolationRun Rest;
				ASSERT_THAT(IsTrue(RunInterpolation(*Groom, Group, TArray<FVector3f>(Group.GetRestGuides()), Rest)));
				TArray<FVector3f> MovedGuides = Group.GetRestGuides();
				for (uint32 PointIndex = GuideCurves.CurvesOffset[MovedGuide]; PointIndex < GuideCurves.CurvesOffset[MovedGuide] + GuideCurves.CurvesCount[MovedGuide]; ++PointIndex)
				{
					MovedGuides[PointIndex].Z += Group.GuidesExtent;
				}
				FStrandsInterpolationRun Moved;
				ASSERT_THAT(IsTrue(RunInterpolation(*Groom, Group, MoveTemp(MovedGuides), Moved)));
				ASSERT_THAT(AreEqual(Moved.Strands.Num(), Rest.Strands.Num()));

				int32 NumMovedPoints = 0;
				int32 NumMovedBySecondGuide = 0;
				for (uint32 CurveIndex = 0; CurveIndex < Group.Data.Strands.GetNumCurves(); ++CurveIndex)
				{
					const bool bFirstGuide = uint32(Interp.CurveSimIndices[CurveIndex].X) == MovedGuide;
					const bool bSecondGuide = !bForceSingleGuide && uint32(Interp.CurveSimIndices[CurveIndex].Y) == MovedGuide && Interp.CurveSimWeights[CurveIndex].Y > 0.0f;
					for (uint32 PointIndex = Curves.CurvesOffset[CurveIndex]; PointIndex < Curves.CurvesOffset[CurveIndex] + Curves.CurvesCount[CurveIndex]; ++PointIndex)
					{
						const bool bMoved = Moved.Strands[PointIndex] != Rest.Strands[PointIndex];
						NumMovedPoints += bMoved ? 1 : 0;
						NumMovedBySecondGuide += bMoved && bSecondGuide && !bFirstGuide ? 1 : 0;
						ASSERT_THAT(IsTrue(bFirstGuide || bSecondGuide || !bMoved, *FString::Printf(TEXT("ForceSingleGuide=%d curve %u point %u moved"), bForceSingleGuide, CurveIndex, PointIndex)));
					}
				}
				ASSERT_THAT(IsTrue(NumMovedPoints > 0, TEXT("Strands follow the moved guide")));
				ASSERT_THAT(IsTrue(bForceSingleGuide || NumMovedBySecondGuide > 0, TEXT("Strands follow their second guide")));
			}
		}

		// Ending control points (triangle strips) are added at build time: same interpolation either way
		TEST_METHOD(TriangleStripsOff)
		{
			if (SkipWithoutGPU()) { return; }
			FScopedCVar<int32> Strips(TEXT("r.HairStrands.Strands.UseTriangleStrips"), 0, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Strands.UseTriangleStrips"), 0)));
			const TStrongObjectPtr<UGroomAsset> Groom(CreateInterpolatedGroom(MakeAttributeHairDescription(true), false));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			ASSERT_THAT(AreEqual(Groom->GetHairGroupsPlatformData()[0].Strands.BulkData.Header.MaxPointPerCurve, uint32(AttributeGroom::NumVertices), TEXT("No ending control point")));
			// The in-memory rebuild reads the cvar too
			InterpolationTest::FGroup Group;
			ASSERT_THAT(IsTrue(InterpolationTest::LoadGroup(*Groom, Group)));
			CheckAgainstReference(*Groom, Group, DisplaceGuides(Group, 0x5719), TEXT("UseTriangleStrips=0"));
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
