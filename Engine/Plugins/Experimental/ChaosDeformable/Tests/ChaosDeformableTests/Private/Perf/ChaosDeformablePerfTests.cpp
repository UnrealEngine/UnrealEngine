// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHelpers.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/PBDTriangleMeshCollisions.h"
#include "Chaos/TriangleMesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"
#include <string>

namespace ChaosDeformableTests::Perf
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	constexpr FSolverReal PerfDt = (FSolverReal)(1. / 30.);
	constexpr int32 PerfNumIterations = 10;
	constexpr int32 PerfFPS = 30;

	// Every ISPC switch the deformable cloth and flesh paths can reach
	const TCHAR* const PerfISPCCVarNames[] =
	{
		TEXT("p.Chaos.Deformable.Evolution.ISPC"),
		TEXT("p.Chaos.SkinPhysicsMesh.ISPC"),
		TEXT("p.Chaos.PreSimulationTransforms.ISPC"),
		TEXT("p.Chaos.PreSubstepInterpolation.ISPC"),
		TEXT("p.Chaos.PostIterationUpdates.ISPC"),
		TEXT("p.Chaos.CalculateBounds.ISPC"),
		TEXT("p.Chaos.DampVelocity.ISPC"),
		TEXT("p.Chaos.Spring.ISPC"),
		TEXT("p.Chaos.XPBDSpring.ISPC"),
		TEXT("p.Chaos.XPBDStretchBias.ISPC"),
		TEXT("p.Chaos.AxialSpring.ISPC"),
		TEXT("p.Chaos.Bending.ISPC"),
		TEXT("p.Chaos.XPBDBending.ISPC"),
		TEXT("p.Chaos.LongRange.ISPC"),
		TEXT("p.Chaos.Spherical.ISPC"),
		TEXT("p.Chaos.VelocityField.ISPC"),
		TEXT("p.Chaos.SoftBodyCollision.ISPC"),
		TEXT("p.Chaos.TriangleMesh.ISPC"),
		TEXT("p.Chaos.KinematicTriangleMeshCollisions.ISPC"),
		TEXT("p.Chaos.PerParticleCollision.ISPC"),
	};

	/** Turns all deformable ISPC switches on or off for the scope, so each benchmark runs once per mode. */
	class FPerfISPCScope
	{
	public:
		explicit FPerfISPCScope(bool bUseISPC)
		{
			for (const TCHAR* const Name : PerfISPCCVarNames)
			{
				CVars.Add(MakeUnique<FScopedCVar>(Name, bUseISPC ? TEXT("1") : TEXT("0")));
			}
		}

	private:
		TArray<TUniquePtr<FScopedCVar>> CVars;
	};

	std::string PerfName(const char* Name, bool bUseISPC, int32 Size = INDEX_NONE)
	{
		std::string Result = Name;
		if (Size != INDEX_NONE)
		{
			Result += " " + std::to_string(Size);
		}
		Result += bUseISPC ? " ISPC" : " NoISPC";
		return Result;
	}

	// N^3 cells, 6 tets per cell along the main diagonal so neighboring cells share face diagonals
	int32 InitSubdividedCubeSoftBody(
		TArray<TVec4<int32>>& OutTetMesh,
		FDeformableEvolution& Evolution,
		int32 GroupId,
		int32 NumCellsPerSide,
		FSolverReal CellSize,
		const FSolverVec3& Offset)
	{
		const int32 NumPerSide = NumCellsPerSide + 1;
		const int32 NumParticles = NumPerSide * NumPerSide * NumPerSide;
		const int32 SoftBodyId = Evolution.AddSoftBody(GroupId, NumParticles, /*bEnable =*/ true);
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);

		auto PointIndex = [NumPerSide](int32 X, int32 Y, int32 Z)
		{
			return (Z * NumPerSide + Y) * NumPerSide + X;
		};

		for (int32 Z = 0; Z < NumPerSide; ++Z)
		{
			for (int32 Y = 0; Y < NumPerSide; ++Y)
			{
				for (int32 X = 0; X < NumPerSide; ++X)
				{
					const int32 Index = PointIndex(X, Y, Z);
					Particles.SetX(Index, Offset + CellSize * FSolverVec3((FSolverReal)X, (FSolverReal)Y, (FSolverReal)Z));
					SetParticleMass(Particles, Index, (FSolverReal)1.);
				}
			}
		}
		ResetStartPose(Particles);

		static const int32 AxisPermutations[6][2] = { { 0, 1 }, { 0, 2 }, { 1, 0 }, { 1, 2 }, { 2, 0 }, { 2, 1 } };
		OutTetMesh.Reset(NumCellsPerSide * NumCellsPerSide * NumCellsPerSide * 6);
		for (int32 Z = 0; Z < NumCellsPerSide; ++Z)
		{
			for (int32 Y = 0; Y < NumCellsPerSide; ++Y)
			{
				for (int32 X = 0; X < NumCellsPerSide; ++X)
				{
					for (const int32 (&Permutation)[2] : AxisPermutations)
					{
						int32 Corner1[3] = { X, Y, Z };
						Corner1[Permutation[0]] += 1;
						int32 Corner2[3] = { Corner1[0], Corner1[1], Corner1[2] };
						Corner2[Permutation[1]] += 1;

						TVec4<int32> Tet(
							PointIndex(X, Y, Z),
							PointIndex(Corner1[0], Corner1[1], Corner1[2]),
							PointIndex(Corner2[0], Corner2[1], Corner2[2]),
							PointIndex(X + 1, Y + 1, Z + 1));

						// Corotated rest shape needs a positive volume
						const FSolverVec3 E1 = Particles.GetX(Tet[1]) - Particles.GetX(Tet[0]);
						const FSolverVec3 E2 = Particles.GetX(Tet[2]) - Particles.GetX(Tet[0]);
						const FSolverVec3 E3 = Particles.GetX(Tet[3]) - Particles.GetX(Tet[0]);
						if (FSolverVec3::DotProduct(FSolverVec3::CrossProduct(E1, E2), E3) < (FSolverReal)0.)
						{
							Swap(Tet[1], Tet[2]);
						}
						OutTetMesh.Add(Tet);
					}
				}
			}
		}
		return SoftBodyId;
	}

	// Square grid on the XY plane, point (X, Y) has index Y * NumPerSide + X
	int32 InitGridClothSoftBody(
		FTriangleMesh& OutTriMesh,
		FDeformableEvolution& Evolution,
		int32 GroupId,
		int32 NumPerSide,
		FSolverReal Spacing,
		const FSolverVec3& Offset)
	{
		const int32 SoftBodyId = Evolution.AddSoftBody(GroupId, NumPerSide * NumPerSide, /*bEnable =*/ true);
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		for (int32 Y = 0; Y < NumPerSide; ++Y)
		{
			for (int32 X = 0; X < NumPerSide; ++X)
			{
				const int32 Index = Y * NumPerSide + X;
				Particles.SetX(Index, Offset + Spacing * FSolverVec3((FSolverReal)X, (FSolverReal)Y, (FSolverReal)0.));
				SetParticleMass(Particles, Index, (FSolverReal)1.);
			}
		}
		ResetStartPose(Particles);

		TArray<TVec3<int32>> Elements;
		Elements.Reserve((NumPerSide - 1) * (NumPerSide - 1) * 2);
		for (int32 Y = 0; Y < NumPerSide - 1; ++Y)
		{
			for (int32 X = 0; X < NumPerSide - 1; ++X)
			{
				const int32 Index0 = Y * NumPerSide + X;
				Elements.Emplace(Index0, Index0 + 1, Index0 + NumPerSide + 1);
				Elements.Emplace(Index0, Index0 + NumPerSide + 1, Index0 + NumPerSide);
			}
		}
		OutTriMesh.Init(MoveTemp(Elements));
		OutTriMesh.GetPointToTriangleMap();
		return SoftBodyId;
	}

	void SetAllKinematic(FDeformableEvolution& Evolution, int32 SoftBodyId)
	{
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			SetParticleKinematic(Particles, ParticleIdx);
		}
	}

	// Cloth LOD with the first row pinned through a MaxDistance weight map, so the step reaches a hanging steady state
	FFakeMeshLOD MakePinnedGridLOD(int32 NumPerSide)
	{
		FFakeMeshLOD LOD = MakeGridLOD(NumPerSide, NumPerSide, /*Spacing =*/ 1.f);
		TArray<float> MaxDistanceMap;
		MaxDistanceMap.Init(1.f, LOD.Positions.Num());
		for (int32 X = 0; X < NumPerSide; ++X)
		{
			MaxDistanceMap[X] = 0.f;
		}
		LOD.AddWeightMap(FName("MaxDistanceMap"), MoveTemp(MaxDistanceMap));
		return LOD;
	}

	TSharedPtr<FManagedArrayCollection> MakePinnedClothPropertyCollection()
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, SolverTestUnlimitedMaxDistance), TEXT("MaxDistanceMap"));
		SetWeightedProperty(Collection, FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
		SetWeightedProperty(Collection, FPBDBendingSpringConstraints::BendingSpringStiffnessName, FVector2f(1.f));
		return Collection;
	}

	TSharedPtr<FManagedArrayCollection> MakeAssetCollisionCollection(FSolverReal SearchRadius, FSolverReal RepulsionRadius)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(FCrossAssetDynamicSpringConstraintCreator::UseAssetCollisionsName, true);
		Properties.AddWeightedFloatValue(FCrossAssetDynamicSpringConstraintCreator::AssetCollisionStiffnessName, FVector2f(10000.f));
		Properties.AddWeightedFloatValue(FCrossAssetDynamicSpringConstraintCreator::AssetCollisionSearchRadiusName, FVector2f(SearchRadius));
		Properties.AddWeightedFloatValue(FCrossAssetDynamicSpringConstraintCreator::AssetCollisionRepulsionRadiusName, FVector2f(RepulsionRadius));
		return Collection;
	}

	// Same wiring as DeformableOffsetGeometricContact, registers point-triangle detection on the evolution
	void SetupAssetCollisionDetection(
		FDeformableEvolution& Evolution,
		const TSharedPtr<FManagedArrayCollection>& DeformableCollection,
		const TArray<const FTriangleMesh*>& TriMeshes,
		const TArray<int32>& NumParticlesPerBody,
		const TSharedRef<FDeformableCrossAssetConstraints>& CrossAssetConstraints,
		FCrossAssetDynamicSpringConstraintCreator& DynamicCreator)
	{
		FCollectionPropertyMutableFacade DeformableProperties(DeformableCollection);
		const TArray<TMap<FGuid, TArray<int32>>> PerAssetGuidMaps = { TMap<FGuid, TArray<int32>>() };
		TMap<int32, TSharedPtr<FDeformableSoftBodyConstraints>> ConstraintsMap;
		const TArray<TArray<TSharedRef<const FManagedArrayCollection>>> PerAssetDeformableCollections = { { DeformableCollection.ToSharedRef() } };
		CrossAssetConstraints->Initialize(&Evolution, PerAssetDeformableCollections, DeformableProperties, PerAssetGuidMaps, ConstraintsMap);
		DynamicCreator.Initialize(&Evolution, DeformableCollection.ToSharedRef(), TriMeshes, NumParticlesPerBody, CrossAssetConstraints);
	}

	struct FGSTwoCubeScene
	{
		TSharedPtr<FManagedArrayCollection> Collection = CreateZeroDampingCollection();
		FCollectionPropertyMutableFacade PropertyCollection{ Collection };
		TUniquePtr<FDeformableEvolution> Evolution = InitDeformableEvolution(PropertyCollection);
		int32 BodyA = INDEX_NONE;
		int32 BodyB = INDEX_NONE;
		FGSFleshSetup SetupA;
		FGSFleshSetup SetupB;
	};

	// Cube A has its top layer pinned, cube B sits next to it along +X; both GS corotated under gravity
	void InitGSTwoCubeScene(FGSTwoCubeScene& Scene, int32 NumCellsPerSide)
	{
		const FSolverReal CellSize = (FSolverReal)1.;
		const FSolverReal CubeSize = CellSize * (FSolverReal)NumCellsPerSide;
		const int32 NumPerSide = NumCellsPerSide + 1;

		TArray<TVec4<int32>> TetMeshA;
		Scene.BodyA = InitSubdividedCubeSoftBody(TetMeshA, *Scene.Evolution, DefaultGroupId, NumCellsPerSide, CellSize, DefaultHeightOffset);
		AddExternalForceConstraint(*Scene.Evolution, Scene.PropertyCollection, Scene.BodyA);
		FSolverParticlesRange ParticlesA = Scene.Evolution->GetSoftBodyParticlesRange(Scene.BodyA);
		const int32 TopLayerStart = NumCellsPerSide * NumPerSide * NumPerSide;
		for (int32 Index = TopLayerStart; Index < ParticlesA.Size(); ++Index)
		{
			SetParticleKinematic(ParticlesA, Index);
		}

		TArray<TVec4<int32>> TetMeshB;
		const FSolverVec3 OffsetB = DefaultHeightOffset + FSolverVec3(CubeSize + CellSize, 0, 0);
		Scene.BodyB = InitSubdividedCubeSoftBody(TetMeshB, *Scene.Evolution, DefaultGroupId, NumCellsPerSide, CellSize, OffsetB);
		AddExternalForceConstraint(*Scene.Evolution, Scene.PropertyCollection, Scene.BodyB);

		Scene.SetupA = AddGSCorotatedConstraint(*Scene.Evolution, Scene.BodyA, TetMeshA, DefaultStiffness);
		Scene.SetupB = AddGSCorotatedConstraint(*Scene.Evolution, Scene.BodyB, TetMeshB, DefaultStiffness);
		Scene.SetupA.GSMainConstraint->AddExternalAcceleration(DefaultGravityVec);
		Scene.SetupB.GSMainConstraint->AddExternalAcceleration(DefaultGravityVec);
	}

	// One isotropic spring per vertex pair between A's +X face and B's -X face
	void AddGSFaceToFaceSprings(FGSTwoCubeScene& Scene, int32 NumCellsPerSide)
	{
		const int32 NumPerSide = NumCellsPerSide + 1;
		TArray<TArray<int32>> SourceIndices;
		TArray<TArray<FSolverReal>> SourceWeights;
		TArray<FSolverReal> Stiffness;
		TArray<TArray<int32>> TargetIndices;
		TArray<TArray<FSolverReal>> TargetWeights;
		for (int32 Z = 0; Z < NumPerSide; ++Z)
		{
			for (int32 Y = 0; Y < NumPerSide; ++Y)
			{
				const int32 RowStart = (Z * NumPerSide + Y) * NumPerSide;
				SourceIndices.Add({ RowStart + NumCellsPerSide });
				SourceWeights.Add({ (FSolverReal)1. });
				Stiffness.Add(DefaultStiffness);
				TargetIndices.Add({ RowStart });
				TargetWeights.Add({ (FSolverReal)1. });
			}
		}
		AddGSCrossAssetSpring(*Scene.Evolution, Scene.BodyA, Scene.BodyB,
			SourceIndices, SourceWeights, Stiffness, TargetIndices, TargetWeights,
			Scene.SetupA.GSMainConstraint, Scene.SetupB.GSMainConstraint,
			/*bIsAnisotropic =*/ false, /*bIsZeroRestLength =*/ false);
	}

	struct FCollisionScene
	{
		TSharedPtr<FManagedArrayCollection> Collection = CreateZeroDampingCollection();
		FCollectionPropertyMutableFacade PropertyCollection{ Collection };
		TUniquePtr<FDeformableEvolution> Evolution = InitDeformableEvolution(PropertyCollection);
		FTriangleMesh StaticTriMesh;
		FTriangleMesh DynamicTriMesh;
		TSharedPtr<FManagedArrayCollection> AssetCollisionCollection;
		TSharedRef<FDeformableCrossAssetConstraints> CrossAssetConstraints = MakeShared<FDeformableCrossAssetConstraints>();
		FCrossAssetDynamicSpringConstraintCreator DynamicCreator;
	};

	// Kinematic grid with a dynamic grid falling onto it from inside the search radius
	void InitCollisionScene(FCollisionScene& Scene, int32 NumPerSide, bool bEnableCollisions)
	{
		const FSolverReal SearchRadius = (FSolverReal)5.;
		const FSolverReal RepulsionRadius = (FSolverReal)1.;
		const int32 StaticBody = InitGridClothSoftBody(Scene.StaticTriMesh, *Scene.Evolution, DefaultGroupId, NumPerSide, (FSolverReal)1., DefaultHeightOffset);
		SetAllKinematic(*Scene.Evolution, StaticBody);

		const int32 DynamicBody = InitGridClothSoftBody(Scene.DynamicTriMesh, *Scene.Evolution, DefaultGroupId, NumPerSide, (FSolverReal)1., DefaultHeightOffset + FSolverVec3((FSolverReal)0.5, (FSolverReal)0.5, (FSolverReal)2.));
		AddExternalForceConstraint(*Scene.Evolution, Scene.PropertyCollection, DynamicBody);
		AddEdgeLengthConstraint(*Scene.Evolution, DynamicBody, Scene.DynamicTriMesh, (FSolverReal)1.);

		if (bEnableCollisions)
		{
			Scene.AssetCollisionCollection = MakeAssetCollisionCollection(SearchRadius, RepulsionRadius);
			SetupAssetCollisionDetection(*Scene.Evolution, Scene.AssetCollisionCollection,
				{ &Scene.StaticTriMesh, &Scene.DynamicTriMesh },
				{ Scene.Evolution->GetSoftBodyParticleNum(StaticBody), Scene.Evolution->GetSoftBodyParticleNum(DynamicBody) },
				Scene.CrossAssetConstraints, Scene.DynamicCreator);
		}
	}

	const auto NoKinematicParticles = [](int32) { return false; };
}

// Test: XPBD corotated tetrahedral constraint Apply cost
// Setup: Subdivided cube with 4^3, 8^3 and 16^3 cells (6 tets per cell), constraint built and initialized outside the timed lambda
// Verify: Timing only, one parallel Apply per measured call
TEST_CASE("DeformablePerfCorotatedXPBDApply", "[ChaosDeformable][Perf][!benchmark]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Perf;

	const int32 NumCellsPerSide = GENERATE(4, 8, 16);
	const bool bUseISPC = GENERATE(true, false);
	const FPerfISPCScope ISPCScope(bUseISPC);

	TSharedPtr<FManagedArrayCollection> Collection = CreateZeroDampingCollection();
	FCollectionPropertyMutableFacade PropertyCollection(Collection);
	TUniquePtr<FDeformableEvolution> Evolution = InitDeformableEvolution(PropertyCollection);

	TArray<TVec4<int32>> TetMesh;
	const int32 SoftBodyId = InitSubdividedCubeSoftBody(TetMesh, *Evolution, DefaultGroupId, NumCellsPerSide, (FSolverReal)1., FSolverVec3(0));
	FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(SoftBodyId);

	TArray<FSolverReal> TetStiffness;
	TetStiffness.Init(DefaultStiffness, TetMesh.Num());
	TArray<FSolverReal> TetNu;
	TetNu.Init(DefaultPoissonRatio, TetMesh.Num());
	TArray<FSolverReal> AlphaJ;
	AlphaJ.Init(DefaultAlphaJ, TetMesh.Num());
	const FXPBDCorotatedTetrahedralConstraints Constraint(Particles, TetMesh, TetStiffness, TetNu, MoveTemp(AlphaJ), FDeformableXPBDCorotatedParams());
	Constraint.Init();

	// Displace the top so the solve does real work
	for (int32 Index = 0; Index < Particles.Size(); ++Index)
	{
		Particles.PAndInvM(Index).P = Particles.GetX(Index) * FSolverVec3((FSolverReal)1., (FSolverReal)1., (FSolverReal)1.2);
	}

	INFO("Cells per side = " << NumCellsPerSide << ", particles = " << Particles.Size() << ", tets = " << TetMesh.Num());
	BENCHMARK_ADVANCED(PerfName("CorotatedXPBDApply", bUseISPC, NumCellsPerSide))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Constraint, &Particles]()
			{
				Constraint.Apply(Particles, PerfDt);
			});
	};
}

// Test: Gauss-Seidel cross-asset spring cost inside a full evolution step
// Setup: Two 8^3-cell GS corotated cubes side by side, cube A top pinned; one spring per vertex pair across the facing faces
// Verify: Timing only, NoSprings is the baseline to subtract from WithSprings
TEST_CASE("DeformablePerfGSCrossAssetSprings", "[ChaosDeformable][Perf][!benchmark]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Perf;

	constexpr int32 NumCellsPerSide = 8;
	const bool bUseISPC = GENERATE(true, false);
	const FPerfISPCScope ISPCScope(bUseISPC);

	FGSTwoCubeScene Baseline;
	InitGSTwoCubeScene(Baseline, NumCellsPerSide);

	FGSTwoCubeScene Springs;
	InitGSTwoCubeScene(Springs, NumCellsPerSide);
	AddGSFaceToFaceSprings(Springs, NumCellsPerSide);

	BENCHMARK_ADVANCED(PerfName("NoSprings", bUseISPC))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Baseline]()
			{
				AdvanceTime(*Baseline.Evolution, Baseline.PropertyCollection, /*NumFrames =*/ 1, PerfNumIterations, PerfFPS);
			});
	};

	BENCHMARK_ADVANCED(PerfName("WithSprings", bUseISPC))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Springs]()
			{
				AdvanceTime(*Springs.Evolution, Springs.PropertyCollection, /*NumFrames =*/ 1, PerfNumIterations, PerfFPS);
			});
	};
}

// Test: Point-triangle offset geometric contact detection cost inside a full evolution step
// Setup: Kinematic grid plus a dynamic grid 2 units above it (search radius 5), ~1k and ~10k particles in total
// Verify: Timing only, NoCollisions is the baseline to subtract from WithCollisions
TEST_CASE("DeformablePerfPointTriangleCollisionDetection", "[ChaosDeformable][Perf][!benchmark]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Perf;

	// Two grids of NumPerSide^2 particles: 2 * 22^2 = 968, 2 * 71^2 = 10082
	const int32 NumPerSide = GENERATE(22, 71);
	const bool bUseISPC = GENERATE(true, false);
	const FPerfISPCScope ISPCScope(bUseISPC);
	INFO("Total particles = " << 2 * NumPerSide * NumPerSide);

	FCollisionScene Baseline;
	InitCollisionScene(Baseline, NumPerSide, /*bEnableCollisions =*/ false);

	FCollisionScene Collisions;
	InitCollisionScene(Collisions, NumPerSide, /*bEnableCollisions =*/ true);

	BENCHMARK_ADVANCED(PerfName("NoCollisions", bUseISPC, 2 * NumPerSide * NumPerSide))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Baseline]()
			{
				AdvanceTime(*Baseline.Evolution, Baseline.PropertyCollection, /*NumFrames =*/ 1, PerfNumIterations, PerfFPS);
			});
	};

	BENCHMARK_ADVANCED(PerfName("WithCollisions", bUseISPC, 2 * NumPerSide * NumPerSide))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Collisions]()
			{
				AdvanceTime(*Collisions.Evolution, Collisions.PropertyCollection, /*NumFrames =*/ 1, PerfNumIterations, PerfFPS);
			});
	};
}

// Test: FUnifiedDeformableSolver cloth frame cost
// Setup: Fake grid mesh cloth of 32x32 and 128x128 points, first row pinned, edge and bending springs, 10 iterations
// Verify: Timing only, one Simulate per measured call
TEST_CASE("DeformablePerfSolverClothStep", "[ChaosDeformable][Perf][!benchmark]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Perf;

	const int32 NumPerSide = GENERATE(32, 128);
	const bool bUseISPC = GENERATE(true, false);
	const FPerfISPCScope ISPCScope(bUseISPC);
	INFO("Grid = " << NumPerSide << "x" << NumPerSide);

	FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(PerfNumIterations) });
	Scene.AddCloth(MakePinnedGridLOD(NumPerSide), MakePinnedClothPropertyCollection());
	// Settle the first frame setup out of the timing
	Scene.Simulate(1);

	BENCHMARK_ADVANCED(PerfName("ClothStep", bUseISPC, NumPerSide))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Scene]()
			{
				Scene.Simulate(1);
			});
	};
}

// Test: SetParticleMassFromTotalMass cost
// Setup: 100x100 grid particle range (10k particles, ~20k triangles) added to a solver
// Verify: Timing only, one full mass computation per measured call
TEST_CASE("DeformablePerfParticleMassFromTotalMass", "[ChaosDeformable][Perf][!benchmark]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Perf;

	constexpr int32 NumPerSide = 100;
	const bool bUseISPC = GENERATE(true, false);
	const FPerfISPCScope ISPCScope(bUseISPC);

	FDeformableSolverTestScene Scene;
	FUnifiedDeformableSolver& Solver = Scene.GetSolver();
	const int32 RangeId = Solver.AddParticles(NumPerSide * NumPerSide, /*GroupId =*/ 0, EDeformableType::None);
	REQUIRE(RangeId != INDEX_NONE);

	TArrayView<FSolverVec3> Xs = Solver.GetParticleXsView(RangeId);
	TArray<TVec3<int32>> Elements;
	for (int32 Y = 0; Y < NumPerSide; ++Y)
	{
		for (int32 X = 0; X < NumPerSide; ++X)
		{
			const int32 Index = Y * NumPerSide + X;
			Xs[Index] = FSolverVec3((FSolverReal)X, (FSolverReal)Y, (FSolverReal)0.);
			if (X < NumPerSide - 1 && Y < NumPerSide - 1)
			{
				Elements.Emplace(Index, Index + 1, Index + NumPerSide + 1);
				Elements.Emplace(Index, Index + NumPerSide + 1, Index + NumPerSide);
			}
		}
	}
	FTriangleMesh Mesh;
	Mesh.Init(MoveTemp(Elements));

	BENCHMARK_ADVANCED(PerfName("SetParticleMassFromTotalMass", bUseISPC))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Solver, &Mesh, RangeId]()
			{
				Solver.SetParticleMassFromTotalMass(RangeId, 1.f, 0.f, Mesh, NoKinematicParticles);
			});
	};
}

// Test: Solver cost of a cloth LOD switch
// Setup: 32x32 fake grid cloth with two identical LODs and identity transition skin data
// Verify: Timing only, SwitchEveryFrame toggles the mesh LOD before each Simulate, SameLOD is the baseline
TEST_CASE("DeformablePerfLODSwitch", "[ChaosDeformable][Perf][!benchmark]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Perf;

	constexpr int32 NumPerSide = 32;
	const bool bUseISPC = GENERATE(true, false);
	const FPerfISPCScope ISPCScope(bUseISPC);

	auto MakeTwoLODs = []()
	{
		TArray<FFakeMeshLOD> LODs;
		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			FFakeMeshLOD& LOD = LODs.Add_GetRef(MakePinnedGridLOD(NumPerSide));
			LOD.TransitionUpSkinData = MakeIdentityTransitionSkinData(LOD.Positions.Num());
			LOD.TransitionDownSkinData = MakeIdentityTransitionSkinData(LOD.Positions.Num());
		}
		return LODs;
	};

	FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(PerfNumIterations) });
	const FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeTwoLODs(), { MakePinnedClothPropertyCollection(), MakePinnedClothPropertyCollection() });
	REQUIRE(Cloth);
	FFakeSimulationMesh& Mesh = Scene.GetMesh(Cloth);
	Scene.Simulate(1);

	BENCHMARK_ADVANCED(PerfName("SameLOD", bUseISPC))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Scene]()
			{
				Scene.Simulate(1);
			});
	};

	int32 CurrentLODIndex = Mesh.GetLODIndex();
	BENCHMARK_ADVANCED(PerfName("SwitchEveryFrame", bUseISPC))(Catch::Benchmark::Chronometer Meter)
	{
		Meter.measure([&Scene, &Mesh, &CurrentLODIndex]()
			{
				CurrentLODIndex = 1 - CurrentLODIndex;
				Mesh.SetLODIndex(CurrentLODIndex);
				Scene.Simulate(1);
			});
	};
}
