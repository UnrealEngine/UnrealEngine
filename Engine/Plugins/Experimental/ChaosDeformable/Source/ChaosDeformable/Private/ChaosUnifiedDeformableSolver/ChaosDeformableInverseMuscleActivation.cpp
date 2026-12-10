// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivation.h"

#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "Chaos/Deformable/MuscleActivationConstraints.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"

namespace Chaos
{
	bool FInverseMuscleActivationConstraints::Initialize(
		int32 InParticleRangeId,
		const TSharedPtr<Softs::FMuscleActivationTetrahedralConstraints>& InMuscleConstraints,
		const TSharedPtr<const FManagedArrayCollection>& RestCollection,
		bool bInClampActivationToOne)
	{
		ParticleRangeId = InParticleRangeId;
		MuscleConstraints = InMuscleConstraints;
		BindingsCollection = RestCollection;
		Rig = FInverseMuscleActivationRig();
		Rig.bClampToOne = bInClampActivationToOne;
		bIsValid = false;

		if (!MuscleConstraints || !BindingsCollection.IsValid())
		{
			return false;
		}

		const FManagedArrayCollection& Collection = *BindingsCollection;
		const GeometryCollection::Facades::FMuscleActivationFacade MuscleFacade(Collection);
		if (MuscleFacade.NumMuscles() == 0 || MuscleFacade.NumStreamlines() == 0)
		{
			return false;
		}

		// Rest vertices back the binding evaluator; they must outlive the evaluator.
		const TManagedArray<FVector3f>* RestVertex = Collection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		if (!RestVertex)
		{
			return false;
		}

		// Streamline tet bindings (authored by FComputeFiberStreamlineNode under MeshId "MuscleStreamlines").
		// ReadBindingsGroup asserts that the bindings schema exists, so check it first.
		using FTetrahedralBindings = GeometryCollection::Facades::FTetrahedralBindings;
		const bool bHasBindingsSchema = Collection.HasAttribute(FTetrahedralBindings::MeshIdAttributeName, FTetrahedralBindings::MeshBindingsGroupName);
		StreamlineBindings = MakeUnique<FTetrahedralBindings>(Collection);
		if (!bHasBindingsSchema || !StreamlineBindings->ReadBindingsGroup(/*TetMeshIdx = */ 0, GeometryCollection::Facades::FMuscleActivationFacade::StreamlineBindingsMeshId, /*LOD = */ 0))
		{
			UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation enabled but no 'MuscleStreamlines' bindings found; add a ComputeFiberStreamline node.");
			return false;
		}
		StreamlineEvaluator = StreamlineBindings->InitEvaluator(RestVertex);
		if (!StreamlineEvaluator.IsValid())
		{
			return false;
		}

		// Fibers, muscles, joints, distal vertex sets and fiber->joint couplings (logs its own setup warnings).
		if (!FInverseMuscleActivationRig::BuildFromCollection(Collection, bInClampActivationToOne, Rig))
		{
			return false;
		}

		bIsValid = true;
		return true;
	}

	void FInverseMuscleActivationConstraints::Solve(
		Softs::FUnifiedDeformableSolver* InSolver,
		const TArray<FTransform>& BoneTransforms,
		const TConstArrayView<int32>& BoneMap,
		const FTransform3f& ComponentToLocalSpace)
	{
		if (!bIsValid || !InSolver || Rig.NumJoints == 0 || Rig.NumFibers == 0)
		{
			return;
		}

		// Current simulated configuration (valid for all particles; the kinematic animation buffer only covers kinematic verts).
		// TODO: streamline moment arms are read from the previous frame's end configuration (one-frame lag vs the target pose);
		// revisit by evaluating against a freshly-skinned target-pose vertex buffer if the lag becomes visible.
		const TConstArrayView<Softs::FSolverVec3> CurrentPositions = InSolver->GetParticleXsView(ParticleRangeId);
		const TConstArrayView<Softs::FPAndInvM> ParticlePAndInvM = InSolver->GetParticlePandInvMsView(ParticleRangeId);
		if (CurrentPositions.Num() == 0)
		{
			return;
		}

		// Tet-binding evaluator consumes current vertex positions in the same (collection-local) index space as the bindings parents.
		// The same positions (and the per-particle inverse masses) feed the core's vertex gravity term.
		TArray<Chaos::TVector<Chaos::FRealSingle, 3>> CurrentVertices;
		TArray<FVector3f> VertexPositions;
		CurrentVertices.SetNumUninitialized(CurrentPositions.Num());
		VertexPositions.SetNumUninitialized(CurrentPositions.Num());
		for (int32 VertexIdx = 0; VertexIdx < CurrentPositions.Num(); ++VertexIdx)
		{
			CurrentVertices[VertexIdx] = CurrentPositions[VertexIdx];
			VertexPositions[VertexIdx] = FVector3f(CurrentPositions[VertexIdx]);
		}
		TArray<float> VertexInvMasses;
		VertexInvMasses.SetNumUninitialized(ParticlePAndInvM.Num());
		for (int32 VertexIdx = 0; VertexIdx < ParticlePAndInvM.Num(); ++VertexIdx)
		{
			VertexInvMasses[VertexIdx] = ParticlePAndInvM[VertexIdx].InvM;
		}

		// Evaluate every streamline point against the deformed mesh.
		TArray<FVector3f> StreamlinePointPositions;
		StreamlinePointPositions.SetNumUninitialized(Rig.NumStreamlinePoints);
		for (int32 PointIdx = 0; PointIdx < Rig.NumStreamlinePoints; ++PointIdx)
		{
			StreamlinePointPositions[PointIdx] = StreamlineEvaluator->GetEmbeddedPosition(PointIdx, CurrentVertices);
		}

		// Joint pivots in solver-local space, from the animated bone transforms (component space) remapped like the flesh kinematic skinning.
		TArray<FVector3f> JointPivots;
		JointPivots.SetNum(Rig.NumJoints);
		for (int32 JointIdx = 0; JointIdx < Rig.NumJoints; ++JointIdx)
		{
			const int32 CollectionBone = Rig.JointBoneIndices[JointIdx];
			FVector3f Pivot = FVector3f::ZeroVector;
			if (BoneMap.IsValidIndex(CollectionBone))
			{
				const int32 SkeletonBone = BoneMap[CollectionBone];
				if (BoneTransforms.IsValidIndex(SkeletonBone))
				{
					const FVector3f ComponentPivot = FVector3f(BoneTransforms[SkeletonBone].GetLocation());
					Pivot = ComponentToLocalSpace.TransformPosition(ComponentPivot);
				}
			}
			JointPivots[JointIdx] = Pivot;
		}

		// Gravity torque RHS contribution.
		const FVector3f Gravity = FVector3f(InSolver->GetGravity());
		TArray<FVector3f> JointGravityTorque;
		ComputeGravityTorqueFromVertices(Rig, JointPivots, VertexPositions, VertexInvMasses, Gravity, JointGravityTorque);

		// Assemble and solve (per-muscle activation = mean of its fibers).
		FInverseMuscleActivationInput Input;
		Input.StreamlinePoints = StreamlinePointPositions;
		Input.JointPivots = JointPivots;
		Input.JointExternalTorque = JointGravityTorque;
		TArray<float> MuscleActivations;
		if (!SolveInverseMuscleActivation(Rig, Input, MuscleActivations))
		{
			return;
		}

		// Push into the muscle constraints.
		for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
		{
			// SetMuscleActivation clamps to [0,1]; for the [0,inf) mode anything above 1 is treated as full contraction.
			MuscleConstraints->SetMuscleActivation(MuscleIdx, Softs::FSolverReal(MuscleActivations[MuscleIdx]));
		}
	}
} // namespace Chaos
