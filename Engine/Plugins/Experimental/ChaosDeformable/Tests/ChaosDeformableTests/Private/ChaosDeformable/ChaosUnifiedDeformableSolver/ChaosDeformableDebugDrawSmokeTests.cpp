// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFleshTestFixture.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Declares.h"
#include "Chaos/PBDAnimDriveConstraint.h"
#include "Chaos/PBDCollisionSpringConstraints.h"
#include "Chaos/PBDLongRangeConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/VelocityField.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "Containers/Set.h"

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	constexpr int32 SmokeDrawNumX = 4;
	constexpr int32 SmokeDrawNumY = 5;
	constexpr float SmokeDrawSpacing = 10.f;

	/** 4x5 cloth with its first row pinned and every feature a cloth debug draw shows. */
	Chaos::FDeformableSimulationCloth* AddSmokeDrawCloth(FDeformableSolverTestScene& Scene)
	{
		using namespace Chaos::Softs;
		FFakeMeshLOD LOD = MakeGridLOD(SmokeDrawNumX, SmokeDrawNumY, SmokeDrawSpacing);
		TArray<FVector3f> AccessoryPositions;
		for (const FVector3f& Position : LOD.Positions)
		{
			AccessoryPositions.Add(Position - FVector3f(0.f, 0.f, 5.f));
		}
		LOD.AddAccessoryMesh(FName("Accessory"), MoveTemp(AccessoryPositions), TArray<FVector3f>(LOD.Normals));
		TArray<float> Weights;
		Weights.Init(1.f, LOD.Positions.Num());
		LOD.AddWeightMap(FName("MaxDistance"), MoveTemp(Weights));
		LOD.AddMorphTarget(TEXT("Raise"), { 5 }, { FVector3f(0.f, 0.f, 2.f) });
		TArray<TTuple<int32, int32, float>>& Tethers = LOD.Tethers.Emplace_GetRef();
		for (int32 Y = 1; Y < SmokeDrawNumY; ++Y)
		{
			Tethers.Emplace(0, Y * SmokeDrawNumX, (float)Y * SmokeDrawSpacing);
		}

		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		TSet<int32>& Pinned = LOD.VertexSets.Add(TEXT("Pinned"));
		for (int32 X = 0; X < SmokeDrawNumX; ++X)
		{
			Pinned.Add(X);
		}
		FCollectionPropertyMutableFacade(Collection).AddStringValue(Chaos::FDeformableSimulationCloth::KinematicVertices3DName, TEXT("Pinned"));
		SetWeightedProperty(Collection, FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, 100.f), TEXT("MaxDistance"));
		SetWeightedProperty(Collection, FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
		SetWeightedProperty(Collection, FPBDBendingSpringConstraints::BendingSpringStiffnessName, FVector2f(1.f));
		SetWeightedProperty(Collection, FPBDLongRangeConstraints::TetherStiffnessName, FVector2f(1.f));
		SetWeightedProperty(Collection, FPBDLongRangeConstraints::TetherScaleName, FVector2f(1.f));
		SetWeightedProperty(Collection, FPBDSphericalBackstopConstraint::BackstopDistanceName, FVector2f(0.f));
		SetWeightedProperty(Collection, FPBDSphericalBackstopConstraint::BackstopRadiusName, FVector2f(100.f));
		SetProperty(Collection, FPBDSphericalBackstopConstraint::UseLegacyBackstopName, false);
		SetWeightedProperty(Collection, FPBDAnimDriveConstraint::AnimDriveStiffnessName, FVector2f(0.5f));
		SetWeightedProperty(Collection, FPBDAnimDriveConstraint::AnimDriveDampingName, FVector2f(0.f));
		SetWeightedProperty(Collection, FVelocityAndPressureField::DragName, FVector2f(0.035f));
		SetWeightedProperty(Collection, FVelocityAndPressureField::LiftName, FVector2f(0.035f));
		SetProperty(Collection, FVelocityAndPressureField::FluidDensityName, 1.225f);
		SetProperty(Collection, FPBDCollisionSpringConstraints::UseSelfCollisionsName, true);
		SetProperty(Collection, FPBDCollisionSpringConstraints::SelfCollisionThicknessName, 0.5f);
		SetProperty(Collection, FPBDCollisionSpringConstraints::SelfCollisionStiffnessName, 0.5f);
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.SetStringValue(Properties.AddValue(FName("ActiveMorphTarget"), 0.5f), TEXT("Raise"));
		return Scene.AddCloth(MoveTemp(LOD), Collection);
	}

	/** Modes that must draw something for the smoke scene cloth; the others only must not crash (no data for them in this scene). */
	const TSet<EDeformableDebugDraw>& GetSmokeDrawClothModes()
	{
		static const TSet<EDeformableDebugDraw> Modes = {
			EDeformableDebugDraw::PhysMeshWired, EDeformableDebugDraw::PhysMeshShaded, EDeformableDebugDraw::AnimMeshWired,
			EDeformableDebugDraw::ParticleIndices, EDeformableDebugDraw::ParticleMass, EDeformableDebugDraw::ElementIndices,
			EDeformableDebugDraw::PointNormals, EDeformableDebugDraw::PointVelocities, EDeformableDebugDraw::AnimNormals,
			EDeformableDebugDraw::OpenEdges, EDeformableDebugDraw::Gravity, EDeformableDebugDraw::LocalSpace, EDeformableDebugDraw::LocalSpaceBoneNames,
			EDeformableDebugDraw::TeleportReset, EDeformableDebugDraw::MaxDistancesAsNumbers, EDeformableDebugDraw::EdgeConstraints,
			EDeformableDebugDraw::BendingConstraints, EDeformableDebugDraw::LongRangeConstraints, EDeformableDebugDraw::Backstops,
			EDeformableDebugDraw::BackstopDistances, EDeformableDebugDraw::MaxDistances, EDeformableDebugDraw::AnimDrive,
			EDeformableDebugDraw::SelfCollisionThickness, EDeformableDebugDraw::Wind, EDeformableDebugDraw::SimMorphTarget,
			EDeformableDebugDraw::WeightMap, EDeformableDebugDraw::AccessoryMesh, EDeformableDebugDraw::AccessoryMeshNormals,
			EDeformableDebugDraw::VelocityScale, EDeformableDebugDraw::WindVelocity };
		return Modes;
	}

	/** Modes that must draw something for the smoke scene flesh cube alone. */
	const TSet<EDeformableDebugDraw>& GetSmokeDrawFleshModes()
	{
		static const TSet<EDeformableDebugDraw> Modes = {
			EDeformableDebugDraw::PhysMeshWired, EDeformableDebugDraw::PhysMeshShaded, EDeformableDebugDraw::ParticleIndices,
			EDeformableDebugDraw::ParticleMass, EDeformableDebugDraw::PointVelocities, EDeformableDebugDraw::Gravity,
			EDeformableDebugDraw::LocalSpace, EDeformableDebugDraw::TeleportReset };
		return Modes;
	}
}

// Test: Every solver debug draw mode on a cloth and a flesh deformable, with and without filters
// Setup: One solver with a feature-complete 4x5 cloth (pinned row, springs, tethers, max distance, backstop, anim drive, aerodynamics, self collision,
//        accessory mesh, morph target, weight map) and a 2x2x2 flesh cube, 5 frames with wind
// Verify: No mode crashes; the cloth modes with data draw something; filtering by soft body, particle or vertex set never draws more than unfiltered
TEST_CASE("DeformableDebugDrawSmoke", "[ChaosDeformable][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FFleshCubeTestDeformable Flesh(MakeFleshCubeRestCollection(/*NumCells =*/ 2, /*CellSize =*/ 10.f, FVector3f(100.f, 0.f, 0.f), /*VertexMass =*/ 1.f, /*Stiffness =*/ 1.e5f),
		MakeFleshCubePropertyCollection(), /*GroupId =*/ 1);
	FDeformableSolverTestScene Scene;
	Scene.GetSolver().SetWindVelocity(Chaos::Softs::FSolverVec3(6.f, 0.f, 8.f));
	Chaos::FDeformableSimulationCloth* const Cloth = AddSmokeDrawCloth(Scene);
	Scene.GetSolver().AddDeformable(&Flesh.Flesh);
	Scene.Simulate(5);
	REQUIRE(GetCurrentParticleRangeId(*Cloth) != INDEX_NONE);
	REQUIRE(GetCurrentParticleRangeId(Flesh.Flesh) != INDEX_NONE);

	FUnifiedDeformableDebugDrawParams Params;
	Params.WeightMapName = FName("MaxDistance");
	Params.MorphTargetName = FName("Raise");
	Params.AccessoryMeshName = FName("Accessory");
	for (int32 ModeIndex = 0; ModeIndex <= (int32)EDeformableDebugDraw::WindVelocity; ++ModeIndex)
	{
		const EDeformableDebugDraw Mode = (EDeformableDebugDraw)ModeIndex;
		INFO("Mode " << ModeIndex);
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, Mode, Params);
		if (GetSmokeDrawClothModes().Contains(Mode))
		{
			CHECK(Draw.GetNumPrimitives() > 0);
		}

		FUnifiedDeformableDebugDrawParams ClothParams = Params;
		ClothParams.Filter.SoftBodyIndex = GetCurrentParticleRangeId(*Cloth);
		FUnifiedDeformableDebugDrawParams FleshParams = Params;
		FleshParams.Filter.SoftBodyIndex = GetCurrentParticleRangeId(Flesh.Flesh);
		FUnifiedDeformableDebugDrawParams ParticleParams = Params;
		ParticleParams.Filter.ParticleIndex = 5;
		FUnifiedDeformableDebugDrawParams VertexSetParams = Params;
		VertexSetParams.Filter.VertexSet = FName("Pinned");
		for (const FUnifiedDeformableDebugDrawParams* const FilteredParams : { &ClothParams, &FleshParams, &ParticleParams, &VertexSetParams })
		{
			CHECK(RecordDebugDraw(Scene, Mode, *FilteredParams).GetNumPrimitives() <= Draw.GetNumPrimitives());
		}
		if (GetSmokeDrawFleshModes().Contains(Mode))
		{
			CHECK(RecordDebugDraw(Scene, Mode, FleshParams).GetNumPrimitives() > 0);
		}
	}
}

// Test: AnimDrive debug draw with an anim drive stiffness that has no weight map
// Setup: 3x3 dynamic cloth, AnimDriveStiffness 0.5 without a weight map (a config node whose "AnimDriveStiffness" map is not painted), one frame
// Verify: The AnimDrive draw draws one line per dynamic particle
TEST_CASE("DeformableSimulationClothAnimDriveConstantStiffnessDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;

	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	SetWeightedProperty(Collection, Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveStiffnessName, FVector2f(0.5f));
	SetWeightedProperty(Collection, Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveDampingName, FVector2f(0.f));
	FDeformableSolverTestScene Scene;
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, 10.f), Collection);
	Scene.Simulate(1);
	const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::AnimDrive);
	CHECK(Draw.GetLines().Num() == Cloth->GetParticlePositions().Num());
}
#endif // CHAOS_DEBUG_DRAW
