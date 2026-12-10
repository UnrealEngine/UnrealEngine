// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Chaos/BlendedXPBDCorotatedConstraints.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/Vector.h"
#include "Chaos/XPBDAnisotropicSpringConstraints.h"
#include "Chaos/XPBDCorotatedConstraints.h"
#include "Common/ChaosDeformableTestHarness.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Templates/UniquePtr.h"

// Graph coloring reorders elements for parallel solves; these tests check that the reorder never changes which parameters an element uses.
namespace ChaosDeformableColoringOrderTests
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	constexpr FSolverReal SolveDt = (FSolverReal)1. / (FSolverReal)30.;
	constexpr int32 NumSolveIterations = 4;
	constexpr FSolverReal Tolerance = (FSolverReal)1e-4;
	constexpr int32 MuscleTet = 1;
	constexpr int32 GridColumns = 12;
	constexpr int32 GridRows = 6;
	constexpr FSolverReal SpringStiffness = (FSolverReal)1000.;

	// Exposes the protected per-element arrays so they can be matched back to the original element order
	class FCorotatedProbe final : public FXPBDCorotatedTetrahedralConstraints
	{
	public:
		using FXPBDCorotatedTetrahedralConstraints::FXPBDCorotatedTetrahedralConstraints;

		int32 NumElements() const { return MeshConstraints.Num(); }
		const TVec4<int32>& GetElement(const int32 Index) const { return MeshConstraints[Index]; }
		PMatrix<FSolverReal, 3, 3> GetDmInverse(const int32 Index) const { return ElementDmInv(Index); }
		PMatrix<FSolverReal, 3, 3> GetDmInverseSave(const int32 Index) const { return ElementDmInvSave(Index); }
		FSolverReal GetMu(const int32 Index) const { return MuElementArray[Index]; }
		FSolverReal GetLambda(const int32 Index) const { return LambdaElementArray[Index]; }
		FSolverReal GetAlphaJ(const int32 Index) const { return AlphaJArray[Index]; }
		int32 NumColors() const { return ConstraintsPerColorStartIndex.Num() - 1; }
	};

	struct FTetFixture
	{
		TArray<TVec4<int32>> Mesh;
		TArray<FSolverVec3> RestPositions;
		TArray<FSolverReal> Stiffness;
		TArray<FSolverReal> Poisson;
		TArray<FSolverReal> AlphaJ;
	};

	// Tets 0 and 1 share particle 0 and tets 2 and 3 are free, so greedy coloring solves them in order 0, 2, 3, 1
	FTetFixture MakeTetFixture()
	{
		FTetFixture Fixture;
		const FSolverVec3 Origins[4] = { FSolverVec3(0), FSolverVec3(0), FSolverVec3(5, 0, 0), FSolverVec3(10, 0, 0) };
		// Distinct scales and one mirrored tet so every element has its own rest shape
		const FSolverReal Scales[4] = { (FSolverReal)1., (FSolverReal)-0.8, (FSolverReal)1.5, (FSolverReal)2. };

		const int32 SharedParticle = Fixture.RestPositions.Add(Origins[0]);
		for (int32 Tet = 0; Tet < 4; ++Tet)
		{
			const int32 BaseParticle = Tet < 2 ? SharedParticle : Fixture.RestPositions.Add(Origins[Tet]);
			const FSolverVec3 Origin = Fixture.RestPositions[BaseParticle];
			const int32 A = Fixture.RestPositions.Add(Origin + FSolverVec3(Scales[Tet], 0, 0));
			const int32 B = Fixture.RestPositions.Add(Origin + FSolverVec3(0, Scales[Tet], 0));
			const int32 C = Fixture.RestPositions.Add(Origin + FSolverVec3(0, 0, Scales[Tet]));
			Fixture.Mesh.Add(TVec4<int32>(BaseParticle, A, B, C));
		}
		Fixture.Stiffness = { (FSolverReal)1e3, (FSolverReal)1e6, (FSolverReal)1e4, (FSolverReal)1e5 };
		Fixture.Poisson = { (FSolverReal)0.1, (FSolverReal)0.25, (FSolverReal)0.35, (FSolverReal)0.45 };
		Fixture.AlphaJ = { (FSolverReal)1., (FSolverReal)1.3, (FSolverReal)0.8, (FSolverReal)1.15 };
		return Fixture;
	}

	void InitParticles(FSolverParticles& Particles, const TArray<FSolverVec3>& RestPositions, const bool bDeform)
	{
		Particles.AddParticles(RestPositions.Num());
		for (int32 Index = 0; Index < RestPositions.Num(); ++Index)
		{
			const FSolverVec3& X = RestPositions[Index];
			Particles.SetX(Index, X);
			Particles.M(Index) = (FSolverReal)1.;
			Particles.InvM(Index) = (FSolverReal)1.;
			Particles.PAndInvM(Index).InvM = (FSolverReal)1.;
			Particles.P(Index) = bDeform ? FSolverVec3((FSolverReal)1.3 * X.X + (FSolverReal)0.1 * X.Y, X.Y, (FSolverReal)0.9 * X.Z) : X;
		}
	}

	TUniquePtr<FCorotatedProbe> MakeCorotated(const FSolverParticles& Particles, const FTetFixture& Fixture, const bool bDoColoring)
	{
		TArray<FSolverReal> AlphaJ = Fixture.AlphaJ;
		return MakeUnique<FCorotatedProbe>(FSolverParticlesRange(Particles), Fixture.Mesh, Fixture.Stiffness, Fixture.Poisson, MoveTemp(AlphaJ),
			FDeformableXPBDCorotatedParams(), (FSolverReal).3, /*bRecordMetric =*/ false, bDoColoring);
	}

	TUniquePtr<FBlendedXPBDCorotatedTetrahedralConstraints> MakeBlended(const FSolverParticles& Particles, const FTetFixture& Fixture, const bool bDoColoring)
	{
		TArray<FSolverReal> AlphaJ = Fixture.AlphaJ;
		return MakeUnique<FBlendedXPBDCorotatedTetrahedralConstraints>(FSolverParticlesRange(Particles), Fixture.Mesh, Fixture.Stiffness, Fixture.Poisson, MoveTemp(AlphaJ),
			FDeformableXPBDCorotatedParams(), /*InZeta =*/ (FSolverReal).5, (FSolverReal).3, /*bRecordMetric =*/ false, bDoColoring);
	}

	// Original element index of every solve slot, recovered from the element vertices
	TArray<int32> GetSolveOrder(const FCorotatedProbe& Probe, const TArray<TVec4<int32>>& Mesh)
	{
		TArray<int32> Order;
		for (int32 Slot = 0; Slot < Probe.NumElements(); ++Slot)
		{
			const TVec4<int32>& Element = Probe.GetElement(Slot);
			const int32 OrigIndex = Mesh.IndexOfByPredicate([&Element](const TVec4<int32>& Tet)
				{
					return Tet[0] == Element[0] && Tet[1] == Element[1] && Tet[2] == Element[2] && Tet[3] == Element[3];
				});
			Order.Add(OrigIndex);
		}
		return Order;
	}

	bool IsMatrixNear(const PMatrix<FSolverReal, 3, 3>& A, const PMatrix<FSolverReal, 3, 3>& B)
	{
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				if (!FMath::IsNearlyEqual(A.GetAt(Row, Col), B.GetAt(Row, Col), Tolerance))
				{
					return false;
				}
			}
		}
		return true;
	}

	// Base reference: Blended hides the two argument ApplyInSerial
	void SolveColored(const FXPBDCorotatedTetrahedralConstraints& Constraints, FSolverParticles& Particles)
	{
		FSolverParticlesRange Range(Particles);
		Constraints.Init();
		for (int32 Iteration = 0; Iteration < NumSolveIterations; ++Iteration)
		{
			Constraints.ApplyInSerial(Range, SolveDt);
		}
	}

	void SolveInOrder(const FXPBDCorotatedTetrahedralConstraints& Constraints, FSolverParticles& Particles, const TArray<int32>& Order)
	{
		FSolverParticlesRange Range(Particles);
		Constraints.Init();
		for (int32 Iteration = 0; Iteration < NumSolveIterations; ++Iteration)
		{
			for (const int32 ElementIndex : Order)
			{
				Constraints.ApplyInSerial(Range, SolveDt, ElementIndex);
			}
		}
	}

	FSolverReal MaxPositionDifference(const FSolverParticles& A, const FSolverParticles& B)
	{
		FSolverReal MaxDifference = (FSolverReal)0.;
		for (int32 Index = 0; Index < (int32)A.Size(); ++Index)
		{
			MaxDifference = FMath::Max(MaxDifference, (A.GetP(Index) - B.GetP(Index)).Size());
		}
		return MaxDifference;
	}

	FSolverReal MaxDisplacementFromRest(const FSolverParticles& Particles)
	{
		FSolverReal MaxDisplacement = (FSolverReal)0.;
		for (int32 Index = 0; Index < (int32)Particles.Size(); ++Index)
		{
			MaxDisplacement = FMath::Max(MaxDisplacement, (Particles.GetP(Index) - Particles.GetX(Index)).Size());
		}
		return MaxDisplacement;
	}

	void CheckPerElementParameters(const FCorotatedProbe& Probe, const FTetFixture& Fixture)
	{
		const TArray<int32> Order = GetSolveOrder(Probe, Fixture.Mesh);
		for (int32 Slot = 0; Slot < Order.Num(); ++Slot)
		{
			const int32 OrigIndex = Order[Slot];
			REQUIRE(OrigIndex != INDEX_NONE);
			const FSolverReal E = Fixture.Stiffness[OrigIndex];
			const FSolverReal Nu = Fixture.Poisson[OrigIndex];
			const FSolverReal ExpectedMu = E / ((FSolverReal)2. * ((FSolverReal)1. + Nu));
			const FSolverReal ExpectedLambda = E * Nu / (((FSolverReal)1. + Nu) * ((FSolverReal)1. - (FSolverReal)2. * Nu));
			INFO("Slot " << Slot << " holds original tet " << OrigIndex);
			CHECK(FMath::IsNearlyEqual(Probe.GetMu(Slot), ExpectedMu, ExpectedMu * Tolerance));
			CHECK(FMath::IsNearlyEqual(Probe.GetLambda(Slot), ExpectedLambda, ExpectedLambda * Tolerance));
			CHECK(FMath::IsNearlyEqual(Probe.GetAlphaJ(Slot), Fixture.AlphaJ[OrigIndex], Tolerance));
			// Rest shape and its muscle/inflation source must describe the same tet
			CHECK(IsMatrixNear(Probe.GetDmInverseSave(Slot), Probe.GetDmInverse(Slot)));
		}
	}

	void CheckEffectiveStiffness(const FXPBDAnisotropicEdgeSpringConstraints& Springs, const TArray<FRealSingle>& VertexWeights, const int32 Component)
	{
		REQUIRE(Springs.GetConstraintsPerColorStartIndex().Num() > 2);
		const TArray<TVec2<int32>>& Constraints = Springs.GetConstraints();
		const TArray<FSolverVec3>& Multipliers = Springs.GetWarpWeftBiasBaseMultipliers();
		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			const TVec2<int32>& Edge = Constraints[ConstraintIndex];
			const FSolverReal MapValue = SpringStiffness * (FSolverReal)0.5 * (VertexWeights[Edge[0]] + VertexWeights[Edge[1]]);
			const FSolverReal Expected = Multipliers[ConstraintIndex][Component] * MapValue;
			INFO("Spring " << ConstraintIndex << " (" << Edge[0] << ", " << Edge[1] << ")");
			CHECK(FMath::IsNearlyEqual(Springs.GetEffectiveStiffness(ConstraintIndex), Expected, SpringStiffness * Tolerance));
		}
	}
}

// Candidate bug: FXPBDCorotatedTetrahedralConstraints::InitColor reorders MeshConstraints/Measure/DmInverse but not MuElementArray/LambdaElementArray/AlphaJArray/DmInverseSave
TEST_CASE("XPBDCorotatedColoringKeepsPerElementParameters", "[ChaosDeformable][Coloring][unit]")
{
	using namespace ChaosDeformableColoringOrderTests;

	const FTetFixture Fixture = MakeTetFixture();
	FSolverParticles Particles;
	InitParticles(Particles, Fixture.RestPositions, /*bDeform =*/ false);

	SECTION("Uncolored")
	{
		const TUniquePtr<FCorotatedProbe> Probe = MakeCorotated(Particles, Fixture, /*bDoColoring =*/ false);
		CheckPerElementParameters(*Probe, Fixture);
	}

	SECTION("Colored")
	{
		const TUniquePtr<FCorotatedProbe> Probe = MakeCorotated(Particles, Fixture, /*bDoColoring =*/ true);
		REQUIRE(Probe->NumColors() > 1);
		const TArray<int32> Order = GetSolveOrder(*Probe, Fixture.Mesh);
		REQUIRE(Order == TArray<int32>({ 0, 2, 3, 1 }));
		CheckPerElementParameters(*Probe, Fixture);
	}
}

// Candidate bug: colored solves read stiffness, incompressibility and inflation of the wrong tet (base and Blended share the base per-element arrays)
TEST_CASE("XPBDCorotatedColoringMatchesUncoloredSolve", "[ChaosDeformable][Coloring][unit]")
{
	using namespace ChaosDeformableColoringOrderTests;

	const FTetFixture Fixture = MakeTetFixture();
	FSolverParticles InitialParticles;
	FSolverParticles ColoredParticles;
	FSolverParticles UncoloredParticles;
	InitParticles(InitialParticles, Fixture.RestPositions, /*bDeform =*/ true);
	InitParticles(ColoredParticles, Fixture.RestPositions, /*bDeform =*/ true);
	InitParticles(UncoloredParticles, Fixture.RestPositions, /*bDeform =*/ true);

	// Coloring is deterministic in mesh and masses, so this order also holds for the Blended constraints
	const TArray<int32> Order = GetSolveOrder(*MakeCorotated(ColoredParticles, Fixture, /*bDoColoring =*/ true), Fixture.Mesh);
	REQUIRE(!Order.Contains(INDEX_NONE));

	SECTION("Corotated")
	{
		SolveColored(*MakeCorotated(ColoredParticles, Fixture, /*bDoColoring =*/ true), ColoredParticles);
		SolveInOrder(*MakeCorotated(UncoloredParticles, Fixture, /*bDoColoring =*/ false), UncoloredParticles, Order);
	}

	SECTION("Blended")
	{
		SolveColored(*MakeBlended(ColoredParticles, Fixture, /*bDoColoring =*/ true), ColoredParticles);
		SolveInOrder(*MakeBlended(UncoloredParticles, Fixture, /*bDoColoring =*/ false), UncoloredParticles, Order);
	}

	// Same elements in the same order, so only the per-element parameters can differ
	CHECK(MaxPositionDifference(UncoloredParticles, InitialParticles) > (FSolverReal)1e-2);
	CHECK(MaxPositionDifference(ColoredParticles, UncoloredParticles) < Tolerance);
}

// Candidate bug: ModifyDmInverseFromMuscleLength takes the original tet index (MuscleActivationConstraints.cpp:139) but writes DmInverse in colored order
TEST_CASE("XPBDCorotatedMuscleLengthChangesOnlyTargetTet", "[ChaosDeformable][Coloring][Muscle][unit]")
{
	using namespace ChaosDeformableColoringOrderTests;

	const FTetFixture Fixture = MakeTetFixture();
	FSolverParticles Particles;
	InitParticles(Particles, Fixture.RestPositions, /*bDeform =*/ false);
	const bool bDoColoring = GENERATE(false, true);
	const TUniquePtr<FCorotatedProbe> Probe = MakeCorotated(Particles, Fixture, bDoColoring);
	const TArray<int32> Order = GetSolveOrder(*Probe, Fixture.Mesh);
	const int32 MuscleSlot = Order.Find(MuscleTet);
	REQUIRE(MuscleSlot != INDEX_NONE);

	TArray<PMatrix<FSolverReal, 3, 3>> Before;
	for (int32 Slot = 0; Slot < Probe->NumElements(); ++Slot)
	{
		Before.Add(Probe->GetDmInverse(Slot));
	}

	const FSolverReal FiberLengthRatio = (FSolverReal)0.5;
	const PMatrix<FSolverReal, 3, 3> FiberDir((FSolverReal)1., (FSolverReal)1., (FSolverReal)1.);
	Probe->ModifyDmInverseFromMuscleLength(MuscleTet, FiberLengthRatio, FiberDir, /*ContractionVolumeScale =*/ (FSolverReal)1.);

	// Identity fiber direction, so the factor is the diagonal contraction matrix itself
	const FSolverReal CrossScale = FMath::Pow(FiberLengthRatio, (FSolverReal)0.5);
	const PMatrix<FSolverReal, 3, 3> Contraction((FSolverReal)1. / FiberLengthRatio, CrossScale, CrossScale);
	INFO("bDoColoring = " << bDoColoring << ", muscle tet slot = " << MuscleSlot);
	for (int32 Slot = 0; Slot < Probe->NumElements(); ++Slot)
	{
		const PMatrix<FSolverReal, 3, 3> Expected = Slot == MuscleSlot ? Contraction * Before[Slot] : Before[Slot];
		INFO("Slot " << Slot << " holds original tet " << Order[Slot]);
		CHECK(IsMatrixNear(Probe->GetDmInverse(Slot), Expected));
	}
}

// Candidate bug: zero activation rewrites DmInverse[i] from DmInverseSave[i], which stay in original order, scrambling colored rest shapes
TEST_CASE("XPBDCorotatedInactiveMuscleKeepsRestShape", "[ChaosDeformable][Coloring][Muscle][unit]")
{
	using namespace ChaosDeformableColoringOrderTests;

	const FTetFixture Fixture = MakeTetFixture();
	FSolverParticles Particles;
	InitParticles(Particles, Fixture.RestPositions, /*bDeform =*/ false);
	const bool bDoColoring = GENERATE(false, true);
	const TUniquePtr<FCorotatedProbe> Probe = MakeCorotated(Particles, Fixture, bDoColoring);
	const TArray<int32> Order = GetSolveOrder(*Probe, Fixture.Mesh);

	TArray<PMatrix<FSolverReal, 3, 3>> Before;
	for (int32 Slot = 0; Slot < Probe->NumElements(); ++Slot)
	{
		Before.Add(Probe->GetDmInverse(Slot));
	}

	// What ApplyMuscleActivation does every substep for a muscle covering all tets at activation 0
	const PMatrix<FSolverReal, 3, 3> FiberDir((FSolverReal)1., (FSolverReal)1., (FSolverReal)1.);
	for (int32 OrigIndex = 0; OrigIndex < Fixture.Mesh.Num(); ++OrigIndex)
	{
		Probe->ModifyDmInverseFromMuscleLength(OrigIndex, /*FiberLengthRatio =*/ (FSolverReal)1., FiberDir, /*ContractionVolumeScale =*/ (FSolverReal)1.);
	}

	INFO("bDoColoring = " << bDoColoring);
	for (int32 Slot = 0; Slot < Probe->NumElements(); ++Slot)
	{
		INFO("Slot " << Slot << " holds original tet " << Order[Slot]);
		CHECK(IsMatrixNear(Probe->GetDmInverse(Slot), Before[Slot]));
	}
}

// Candidate bug: ModifyDmInverseSaveFromInflationVolumeScale writes the original slot of DmInverseSave and DmInverse, the latter in colored order
TEST_CASE("XPBDCorotatedInflationChangesOnlyTargetTet", "[ChaosDeformable][Coloring][Muscle][unit]")
{
	using namespace ChaosDeformableColoringOrderTests;

	const FTetFixture Fixture = MakeTetFixture();
	FSolverParticles Particles;
	InitParticles(Particles, Fixture.RestPositions, /*bDeform =*/ false);
	const bool bDoColoring = GENERATE(false, true);
	const TUniquePtr<FCorotatedProbe> Probe = MakeCorotated(Particles, Fixture, bDoColoring);
	const TArray<int32> Order = GetSolveOrder(*Probe, Fixture.Mesh);
	const int32 MuscleSlot = Order.Find(MuscleTet);
	REQUIRE(MuscleSlot != INDEX_NONE);

	TArray<PMatrix<FSolverReal, 3, 3>> Before;
	for (int32 Slot = 0; Slot < Probe->NumElements(); ++Slot)
	{
		Before.Add(Probe->GetDmInverse(Slot));
	}

	const FSolverReal InflationVolumeScale = (FSolverReal)2.;
	const PMatrix<FSolverReal, 3, 3> FiberDir((FSolverReal)1., (FSolverReal)1., (FSolverReal)1.);
	Probe->ModifyDmInverseSaveFromInflationVolumeScale(MuscleTet, InflationVolumeScale, FiberDir);
	// An inactive muscle afterwards must keep the inflated rest shape
	Probe->ModifyDmInverseFromMuscleLength(MuscleTet, /*FiberLengthRatio =*/ (FSolverReal)1., FiberDir, /*ContractionVolumeScale =*/ (FSolverReal)1.);

	const FSolverReal CrossScale = FMath::InvSqrt(InflationVolumeScale);
	const PMatrix<FSolverReal, 3, 3> Inflation((FSolverReal)1., CrossScale, CrossScale);
	INFO("bDoColoring = " << bDoColoring << ", muscle tet slot = " << MuscleSlot);
	for (int32 Slot = 0; Slot < Probe->NumElements(); ++Slot)
	{
		const PMatrix<FSolverReal, 3, 3> Expected = Slot == MuscleSlot ? Inflation * Before[Slot] : Before[Slot];
		INFO("Slot " << Slot << " holds original tet " << Order[Slot]);
		CHECK(IsMatrixNear(Probe->GetDmInverse(Slot), Expected));
		CHECK(IsMatrixNear(Probe->GetDmInverseSave(Slot), Expected));
	}
}

// Candidate bug: FXPBDAnisotropicEdgeSpringConstraints::InitColor reorders the unused base Stiffness instead of StiffnessWarp (XPBDAnisotropicSpringConstraints.cpp:452)
TEST_CASE("XPBDAnisotropicEdgeSpringColoringKeepsStiffnessMaps", "[ChaosDeformable][Coloring][Cloth][unit]")
{
	using namespace ChaosDeformableColoringOrderTests;

	// Grid in the XY plane with UV = XY (X weft, Y warp); over 100 springs so shipping and test builds also color
	FSolverParticles Particles;
	Particles.AddParticles(GridColumns * GridRows);
	TArray<FRealSingle> VertexWeights;
	for (int32 Index = 0; Index < GridColumns * GridRows; ++Index)
	{
		Particles.SetX(Index, FSolverVec3((FSolverReal)(Index % GridColumns), (FSolverReal)(Index / GridColumns), (FSolverReal)0.));
		Particles.P(Index) = Particles.GetX(Index);
		Particles.M(Index) = (FSolverReal)1.;
		Particles.InvM(Index) = (FSolverReal)1.;
		Particles.PAndInvM(Index).InvM = (FSolverReal)1.;
		VertexWeights.Add((FRealSingle)Index / (FRealSingle)(GridColumns * GridRows - 1));
	}

	auto PatternPosition = [](const int32 Index)
		{
			return FVec2f((FRealSingle)(Index % GridColumns), (FRealSingle)(Index / GridColumns));
		};
	TArray<TVec3<int32>> Elements;
	TArray<TVec3<FVec2f>> PatternPositions;
	for (int32 Row = 0; Row < GridRows - 1; ++Row)
	{
		for (int32 Column = 0; Column < GridColumns - 1; ++Column)
		{
			const int32 A = Row * GridColumns + Column;
			const int32 B = A + 1;
			const int32 C = A + GridColumns + 1;
			const int32 D = A + GridColumns;
			Elements.Add(TVec3<int32>(A, B, C));
			PatternPositions.Add(TVec3<FVec2f>(PatternPosition(A), PatternPosition(B), PatternPosition(C)));
			Elements.Add(TVec3<int32>(A, C, D));
			PatternPositions.Add(TVec3<FVec2f>(PatternPosition(A), PatternPosition(C), PatternPosition(D)));
		}
	}
	FTriangleMesh TriangleMesh;
	TriangleMesh.Init(MoveTemp(Elements));

	const TConstArrayView<FRealSingle> NoMap;
	const FSolverVec2 Zero((FSolverReal)0., (FSolverReal)0.);
	const FSolverVec2 One((FSolverReal)1., (FSolverReal)1.);
	const FSolverVec2 MapRange((FSolverReal)0., SpringStiffness);
	const TArray<FVector3f> NoPreResizedPositions;

	// Weft is reordered correctly today, it validates the expectation
	SECTION("WeftMap")
	{
		const FXPBDAnisotropicEdgeSpringConstraints Springs(FSolverParticlesRange(Particles), TriangleMesh, PatternPositions,
			/*bUse3dRestLengths =*/ true, /*bSavePreResizedSimPosition3D =*/ false, NoPreResizedPositions, /*MeshScale =*/ (FSolverReal)1.,
			NoMap, VertexWeights, NoMap, NoMap, NoMap, NoMap,
			Zero, MapRange, Zero, Zero, One, One);
		CheckEffectiveStiffness(Springs, VertexWeights, /*Component =*/ 0);
	}

	SECTION("WarpMap")
	{
		const FXPBDAnisotropicEdgeSpringConstraints Springs(FSolverParticlesRange(Particles), TriangleMesh, PatternPositions,
			/*bUse3dRestLengths =*/ true, /*bSavePreResizedSimPosition3D =*/ false, NoPreResizedPositions, /*MeshScale =*/ (FSolverReal)1.,
			VertexWeights, NoMap, NoMap, NoMap, NoMap, NoMap,
			MapRange, Zero, Zero, Zero, One, One);
		CheckEffectiveStiffness(Springs, VertexWeights, /*Component =*/ 1);
	}
}

// Candidate bug: the constructors without AlphaJ leave AlphaJArray empty, but GetPolarDelta/GetDeterminantDelta index it (XPBDCorotatedConstraints.cpp:456,516)
TEST_CASE("XPBDCorotatedConstructorWithoutAlphaJApply", "[ChaosDeformable][Coloring][unit][.][CandidateBug]")
{
	using namespace ChaosDeformableColoringOrderTests;

	const FTetFixture Fixture = MakeTetFixture();
	FSolverParticles Particles;
	InitParticles(Particles, Fixture.RestPositions, /*bDeform =*/ true);
	const FXPBDCorotatedTetrahedralConstraints Constraints(Particles, Fixture.Mesh, Fixture.Stiffness, (FSolverReal).3, /*bRecordMetric =*/ false);
	SolveColored(Constraints, Particles);
	CHECK(MaxDisplacementFromRest(Particles) > (FSolverReal)0.);
}
