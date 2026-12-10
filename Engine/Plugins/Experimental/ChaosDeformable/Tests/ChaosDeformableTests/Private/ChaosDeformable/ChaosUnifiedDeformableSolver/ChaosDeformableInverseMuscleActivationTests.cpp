// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFleshTestFixture.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/MuscleActivationConstraints.h"
#include "Chaos/Matrix.h"
#include "Chaos/Vector.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivation.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/Facades/CollectionTetrahedralBindingsFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/TransformCollection.h"
#include "Math/Transform.h"

namespace ChaosDeformableTests::Private
{
	constexpr int32 InverseTestNumCells = 2;
	constexpr float InverseTestCellSize = 10.f;
	constexpr float InverseTestSize = InverseTestNumCells * InverseTestCellSize;
	// 3 solver rows per joint and a 64 row cap
	constexpr int32 InverseTestMaxJoints = 21;

	/** Which parts of the inverse activation authoring the rest collection carries. */
	struct FInverseTestSetup
	{
		bool bMuscle = true;
		bool bStreamline = true;
		bool bBindingsSchema = true;
		bool bBindingsGroup = true;
		bool bJointAttributes = true;
		int32 NumEnabledJoints = 1;
	};

	int32 GetInverseTestOriginVertex()
	{
		return FleshCubeVertexIndex(InverseTestNumCells / 2, InverseTestNumCells / 2, InverseTestNumCells, InverseTestNumCells);
	}

	int32 GetInverseTestInsertionVertex()
	{
		return FleshCubeVertexIndex(InverseTestNumCells / 2, InverseTestNumCells / 2, 0, InverseTestNumCells);
	}

	/**
	 * Flesh cube centered on X/Y with its top layer kinematic on root bone 0 and the rest on bone 1 (a chain of NumEnabledJoints + 1 bones),
	 * one vertical muscle from the top center (origin) to the bottom center (insertion), one two point streamline bound to those vertices.
	 */
	TSharedPtr<FManagedArrayCollection> MakeInverseTestCollection(const FInverseTestSetup& Setup)
	{
		const TSharedPtr<FManagedArrayCollection> Collection = MakeFleshCubeRestCollection(InverseTestNumCells, InverseTestCellSize,
			FVector3f(-InverseTestSize * 0.5f, -InverseTestSize * 0.5f, 0.f), /*VertexMass =*/ 1.f, /*Stiffness =*/ 1.e5f);
		const int32 NumBones = FMath::Max(Setup.NumEnabledJoints + 1, 2);
		const TArray<int32> TopLayer = GetFleshCubeLayer(InverseTestNumCells, InverseTestNumCells);
		SetFleshKinematicVertices(*Collection, TopLayer, NumBones);
		{
			GeometryCollection::Facades::FVertexBoneWeightsFacade BoneWeights(*Collection);
			for (int32 VertexIndex = 0; VertexIndex < Collection->NumElements(FGeometryCollection::VerticesGroup); ++VertexIndex)
			{
				BoneWeights.AddBoneWeight(VertexIndex, TopLayer.Contains(VertexIndex) ? 0 : 1, 1.f);
			}
		}

		const int32 Origin = GetInverseTestOriginVertex();
		const int32 Insertion = GetInverseTestInsertionVertex();
		const TManagedArray<FVector3f>& Vertex = Collection->GetAttribute<FVector3f>(FName("Vertex"), FGeometryCollection::VerticesGroup);

		using GeometryCollection::Facades::FMuscleActivationFacade;
		if (Setup.bMuscle)
		{
			const int32 NumTets = Collection->NumElements(FName("Tetrahedral"));
			FMuscleActivationFacade Facade(*Collection);
			GeometryCollection::Facades::FMuscleActivationData Data;
			Data.GeometryGroupIndex = 0;
			for (int32 TetIndex = 0; TetIndex < NumTets; ++TetIndex)
			{
				Data.MuscleActivationElement.Add(TetIndex);
			}
			Data.OriginInsertionPair = FIntVector2(Origin, Insertion);
			Data.OriginInsertionRestLength = InverseTestSize;
			Data.FiberDirectionMatrix.Init(Chaos::PMatrix33d(Chaos::FVec3(0., 0., 1.), Chaos::FVec3(1., 0., 0.), Chaos::FVec3(0., 1., 0.)), NumTets);
			Data.ContractionVolumeScale.Init(1.f, NumTets);
			Data.PeakIsometricTension = 1.f;
			Facade.AddMuscleActivationData(Data);

			if (Setup.bStreamline)
			{
				const int32 StreamlineIndex = Collection->AddElements(1, FMuscleActivationFacade::StreamlineGroupName);
				const int32 PointStart = Collection->AddElements(2, FMuscleActivationFacade::StreamlinePointGroupName);
				Collection->ModifyAttribute<int32>(FMuscleActivationFacade::StreamlineMuscleIndex, FMuscleActivationFacade::StreamlineGroupName)[StreamlineIndex] = 0;
				Collection->ModifyAttribute<float>(FMuscleActivationFacade::StreamlineRestLength, FMuscleActivationFacade::StreamlineGroupName)[StreamlineIndex] = InverseTestSize;
				Collection->ModifyAttribute<int32>(FMuscleActivationFacade::StreamlinePointStart, FMuscleActivationFacade::StreamlineGroupName)[StreamlineIndex] = PointStart;
				Collection->ModifyAttribute<int32>(FMuscleActivationFacade::StreamlinePointCount, FMuscleActivationFacade::StreamlineGroupName)[StreamlineIndex] = 2;
				TManagedArray<FVector3f>& Points = Collection->ModifyAttribute<FVector3f>(FMuscleActivationFacade::StreamlinePointPosition, FMuscleActivationFacade::StreamlinePointGroupName);
				Points[PointStart] = Vertex[Origin];
				Points[PointStart + 1] = Vertex[Insertion];
			}
		}

		if (Setup.bBindingsSchema)
		{
			GeometryCollection::Facades::FTetrahedralBindings Bindings(*Collection);
			Bindings.DefineSchema();
			if (Setup.bBindingsGroup)
			{
				// Each streamline point sits exactly on its vertex: full weight on the first parent, no offset
				Bindings.AddBindingsGroup(/*TetMeshIdx =*/ 0, FMuscleActivationFacade::StreamlineBindingsMeshId, /*LOD =*/ 0);
				const TArray<FIntVector4> Parents = { FIntVector4(Origin, 0, 1, 2), FIntVector4(Insertion, 0, 1, 2) };
				const TArray<FVector4f> Weights = { FVector4f(1.f, 0.f, 0.f, 0.f), FVector4f(1.f, 0.f, 0.f, 0.f) };
				const TArray<FVector3f> Offsets = { FVector3f::ZeroVector, FVector3f::ZeroVector };
				const TArray<float> Masks = { 1.f, 1.f };
				Bindings.SetBindingsData(Parents, Weights, Offsets, Masks);
			}
		}

		if (Setup.bJointAttributes)
		{
			TManagedArray<int32>& Parent = Collection->AddAttribute<int32>(FTransformCollection::ParentAttribute, FTransformCollection::TransformGroup);
			TManagedArray<bool>& JointEnabled = Collection->AddAttribute<bool>(FName("InverseDynamicsJointEnabled"), FTransformCollection::TransformGroup);
			for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
			{
				Parent[BoneIndex] = BoneIndex - 1;
				JointEnabled[BoneIndex] = BoneIndex >= 1 && BoneIndex <= Setup.NumEnabledJoints;
			}
		}
		return Collection;
	}

	bool InitializeInverseTest(const FInverseTestSetup& Setup)
	{
		Chaos::FInverseMuscleActivationConstraints InverseActivation;
		const bool bInitialized = InverseActivation.Initialize(/*InParticleRangeId =*/ 0, MakeShared<Chaos::Softs::FMuscleActivationTetrahedralConstraints>(),
			MakeInverseTestCollection(Setup), /*bInClampActivationToOne =*/ true);
		CHECK(InverseActivation.IsValid() == bInitialized);
		return bInitialized;
	}

	/** Flesh over the inverse test collection with curve driven muscle constraints, so the test owns the inverse solve. */
	struct FInverseTestFlesh
	{
		explicit FInverseTestFlesh(const TSharedPtr<const FManagedArrayCollection>& RestCollection)
			: Deformable(RestCollection, MakeProperties())
		{
		}

		static TSharedPtr<const FManagedArrayCollection> MakeProperties()
		{
			const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
			SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::OverrideMuscleActivationWithAnimatedCurvesName, true);
			return Properties;
		}

		FFleshCubeTestDeformable Deformable;
	};

	TSharedPtr<Chaos::Softs::FMuscleActivationTetrahedralConstraints> GetInverseTestMuscles(FDeformableSolverTestScene& Scene, const Chaos::FDeformableSimulationFlesh& Flesh)
	{
		const Chaos::FDeformableFleshConstraints* const FleshConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Flesh));
		return FleshConstraints ? FleshConstraints->GetMuscleActivationConstraints() : TSharedPtr<Chaos::Softs::FMuscleActivationTetrahedralConstraints>();
	}
}

// Test: FInverseMuscleActivationConstraints::Initialize setup validation
// Setup: Flesh cube rest collections with one vertical muscle, missing one authoring piece at a time (muscle, streamline, bindings, joints)
// Verify: Initialize returns false and leaves the solver invalid for every incomplete setup and past the 21 joint cap, true for a complete one
TEST_CASE("DeformableInverseMuscleActivationInitialize", "[ChaosDeformable][Flesh][Muscle][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	SECTION("CompleteSetupSucceeds")
	{
		CHECK(InitializeInverseTest(FInverseTestSetup()));
	}

	SECTION("NullInputsFail")
	{
		Chaos::FInverseMuscleActivationConstraints InverseActivation;
		CHECK_FALSE(InverseActivation.Initialize(0, nullptr, MakeInverseTestCollection(FInverseTestSetup()), true));
		CHECK_FALSE(InverseActivation.Initialize(0, MakeShared<Chaos::Softs::FMuscleActivationTetrahedralConstraints>(), nullptr, true));
		CHECK_FALSE(InverseActivation.IsValid());
	}

	SECTION("NoMusclesFails")
	{
		FInverseTestSetup Setup;
		Setup.bMuscle = false;
		CHECK_FALSE(InitializeInverseTest(Setup));
	}

	SECTION("NoStreamlinesFails")
	{
		FInverseTestSetup Setup;
		Setup.bStreamline = false;
		CHECK_FALSE(InitializeInverseTest(Setup));
	}

	SECTION("NoBindingsGroupFails")
	{
		FInverseTestSetup Setup;
		Setup.bBindingsGroup = false;
		CHECK_FALSE(InitializeInverseTest(Setup));
	}

	SECTION("NoJointAttributesFails")
	{
		FInverseTestSetup Setup;
		Setup.bJointAttributes = false;
		CHECK_FALSE(InitializeInverseTest(Setup));
	}

	SECTION("NoEnabledJointsFails")
	{
		FInverseTestSetup Setup;
		Setup.NumEnabledJoints = 0;
		CHECK_FALSE(InitializeInverseTest(Setup));
	}

	SECTION("JointCap")
	{
		FInverseTestSetup Setup;
		Setup.NumEnabledJoints = InverseTestMaxJoints;
		CHECK(InitializeInverseTest(Setup));
		Setup.NumEnabledJoints = InverseTestMaxJoints + 1;
		CHECK_FALSE(InitializeInverseTest(Setup));
	}

	SECTION("ReinitializeAfterFailureStaysInvalid")
	{
		Chaos::FInverseMuscleActivationConstraints InverseActivation;
		const TSharedPtr<Chaos::Softs::FMuscleActivationTetrahedralConstraints> Muscles = MakeShared<Chaos::Softs::FMuscleActivationTetrahedralConstraints>();
		REQUIRE(InverseActivation.Initialize(0, Muscles, MakeInverseTestCollection(FInverseTestSetup()), true));
		FInverseTestSetup Setup;
		Setup.NumEnabledJoints = 0;
		CHECK_FALSE(InverseActivation.Initialize(0, Muscles, MakeInverseTestCollection(Setup), true));
		CHECK_FALSE(InverseActivation.IsValid());
	}
}

// Test: FInverseMuscleActivationConstraints::Initialize on a collection with streamlines but no tetrahedral bindings schema
// Setup: Complete muscle and streamline authoring, joints enabled, no FTetrahedralBindings::DefineSchema on the collection
// Verify: Initialize returns false like the other incomplete setups
// Candidate bug: Initialize calls FTetrahedralBindings::ReadBindingsGroup, which check()s the MeshId attribute, instead of returning false when the schema is absent
TEST_CASE("DeformableInverseMuscleActivationMissingBindingsSchema", "[ChaosDeformable][Flesh][Muscle][.][CandidateBug]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FInverseTestSetup Setup;
	Setup.bBindingsSchema = false;
	CHECK_FALSE(InitializeInverseTest(Setup));
}

// Test: FInverseMuscleActivationConstraints::Solve
// Setup: Inverse test flesh in a solver, curve driven muscle constraints; the joint pivot is the bone 1 transform passed to Solve
// Verify: Solve on an uninitialized or failed solver leaves the activations untouched; a gravity torque the fiber can cancel saturates the clamped
// activation, a centered pivot (no gravity torque) needs none
TEST_CASE("DeformableInverseMuscleActivationSolve", "[ChaosDeformable][Flesh][Muscle][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const TSharedPtr<FManagedArrayCollection> RestCollection = MakeInverseTestCollection(FInverseTestSetup());
	FInverseTestFlesh TestFlesh(RestCollection);
	FDeformableSolverTestScene Scene;
	Scene.GetSolver().AddDeformable(&TestFlesh.Deformable.Flesh);
	const int32 ParticleRangeId = GetCurrentParticleRangeId(TestFlesh.Deformable.Flesh);
	const TSharedPtr<Chaos::Softs::FMuscleActivationTetrahedralConstraints> Muscles = GetInverseTestMuscles(Scene, TestFlesh.Deformable.Flesh);
	REQUIRE(Muscles.IsValid());
	REQUIRE(Muscles->NumMuscles() == 1);

	const TArray<int32> BoneMap = { 0, 1 };
	TArray<FTransform> BoneTransforms = { FTransform::Identity, FTransform::Identity };

	SECTION("SolveOnUninitializedIsNoOp")
	{
		REQUIRE(Muscles->SetMuscleActivation(0, 0.25f));
		Chaos::FInverseMuscleActivationConstraints InverseActivation;
		InverseActivation.Solve(nullptr, BoneTransforms, BoneMap, FTransform3f::Identity);
		InverseActivation.Solve(&Scene.GetSolver(), BoneTransforms, BoneMap, FTransform3f::Identity);
		CHECK_FALSE(InverseActivation.IsValid());
		CHECK(Muscles->GetMuscleActivation(0) == 0.25f);
	}

	SECTION("SolveAfterFailedInitializeIsNoOp")
	{
		REQUIRE(Muscles->SetMuscleActivation(0, 0.25f));
		FInverseTestSetup Setup;
		Setup.NumEnabledJoints = 0;
		Chaos::FInverseMuscleActivationConstraints InverseActivation;
		REQUIRE_FALSE(InverseActivation.Initialize(ParticleRangeId, Muscles, MakeInverseTestCollection(Setup), true));
		BoneTransforms[1].SetTranslation(FVector(InverseTestSize * 0.5, 0., InverseTestSize));
		InverseActivation.Solve(&Scene.GetSolver(), BoneTransforms, BoneMap, FTransform3f::Identity);
		CHECK(Muscles->GetMuscleActivation(0) == 0.25f);
	}

	SECTION("GravityTorqueDrivesActivation")
	{
		Chaos::FInverseMuscleActivationConstraints InverseActivation;
		REQUIRE(InverseActivation.Initialize(ParticleRangeId, Muscles, RestCollection, /*bInClampActivationToOne =*/ true));

		// Pivot over the +X edge: the hanging mass pulls a torque about Y that the vertical fiber, inserted at the bottom center, can oppose
		BoneTransforms[1].SetTranslation(FVector(InverseTestSize * 0.5, 0., InverseTestSize));
		InverseActivation.Solve(&Scene.GetSolver(), BoneTransforms, BoneMap, FTransform3f::Identity);
		const float OffsetActivation = (float)Muscles->GetMuscleActivation(0);

		// Pivot over the center: the gravity torque cancels out by symmetry
		BoneTransforms[1].SetTranslation(FVector(0., 0., InverseTestSize));
		InverseActivation.Solve(&Scene.GetSolver(), BoneTransforms, BoneMap, FTransform3f::Identity);
		const float CenteredActivation = (float)Muscles->GetMuscleActivation(0);

		INFO("Activation: offset pivot " << OffsetActivation << ", centered pivot " << CenteredActivation);
		CHECK(FMath::IsFinite(OffsetActivation));
		CHECK(FMath::IsFinite(CenteredActivation));
		// Unit peak tension against ~1.8e5 of gravity torque saturates the [0, 1] bound
		CHECK_THAT(OffsetActivation, Catch::Matchers::WithinAbs(1.f, 1.e-4f));
		CHECK_THAT(CenteredActivation, Catch::Matchers::WithinAbs(0.f, 1.e-3f));
	}
}
