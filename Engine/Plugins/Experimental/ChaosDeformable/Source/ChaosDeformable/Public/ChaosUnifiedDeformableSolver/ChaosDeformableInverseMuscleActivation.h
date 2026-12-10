// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/Real.h"
#include "Chaos/Vector.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "GeometryCollection/Facades/CollectionTetrahedralBindingsFacade.h"
#include "Templates/UniquePtr.h"

struct FManagedArrayCollection;

namespace Chaos
{
	namespace Softs
	{
		class FUnifiedDeformableSolver;
		class FMuscleActivationTetrahedralConstraints;
	}

	// Solves for per-muscle activations that produce the joint torques needed to statically hold the animated pose,
	// following Han et al. 2024 "A Neural Network Model for Efficient Musculoskeletal-Driven Skin Deformation", section 6.
	//
	// Per fiber streamline beta (a line of action between an origin and insertion bone), endpoint tension is
	//     f_beta = sigma_max,beta * (f_p(l_beta) + a_beta * f_a(l_beta)) * n_beta
	// with active f_a(l) = l(2-l) on [0,2] and passive f_p(l) = f_p(l) = e^(l-1) - 1 for l>1 (l = current/rest streamline length).
	// We minimize the sigma_max-weighted energy 1/2 a^T Sigma_max a subject to per-joint torque equilibrium W a + b = 0,
	// solved via the Schur system (W Sigma_max^-1 W^T) of size 3*NumJoints, with box bounds enforced by NNLS active-set.
	// The resulting per-muscle activation (mean of its fibers) is written into the shared FMuscleActivationTetrahedralConstraints
	// for the existing per-substep ApplyMuscleActivation contraction path to consume.
	// This class is the solver adapter: it gathers the solver state (positions, masses, gravity, joint pivots) into an
	// FInverseMuscleActivationInput and calls the solver-independent core (ChaosDeformableInverseMuscleActivationCore.h).
	class FInverseMuscleActivationConstraints
	{
	public:
		FInverseMuscleActivationConstraints() = default;
		~FInverseMuscleActivationConstraints() = default;

		// Builds the solve topology from the rest collection: streamline bindings, fiber->muscle map, per-fiber sigma_max
		// and rest length, enabled joints + their distal-vertex sets, and the vertex->bone map. Returns false if setup is incomplete.
		bool Initialize(
			int32 InParticleRangeId,
			const TSharedPtr<Softs::FMuscleActivationTetrahedralConstraints>& InMuscleConstraints,
			const TSharedPtr<const FManagedArrayCollection>& RestCollection,
			bool bInClampActivationToOne);

		bool IsValid() const { return bIsValid; }

		// Per-frame: evaluate current streamline geometry against the posed mesh, assemble and solve the
		// torque-equilibrium NNLS problem, then write the resulting per-muscle activations into the muscle constraints.
		// BoneTransforms are component-space (skeleton-bone indexed); BoneMap maps collection transform-bone -> skeleton bone;
		// ComponentToLocalSpace maps component space into the solver-local space used by the particle positions.
		void Solve(
			Softs::FUnifiedDeformableSolver* InSolver,
			const TArray<FTransform>& BoneTransforms,
			const TConstArrayView<int32>& BoneMap,
			const FTransform3f& ComponentToLocalSpace);

	private:
		int32 ParticleRangeId = INDEX_NONE;
		TSharedPtr<Softs::FMuscleActivationTetrahedralConstraints> MuscleConstraints;
		bool bIsValid = false;

		// Solve topology (fibers, muscles, joints, distal vertex sets), shared with the solver-independent core.
		FInverseMuscleActivationRig Rig;

		// Streamline bindings, evaluated against the deformed tet mesh each frame. The rest collection copy backs the
		// evaluator's parents/weights and the rest-vertex array, so it must outlive StreamlineEvaluator.
		TSharedPtr<const FManagedArrayCollection> BindingsCollection;
		TUniquePtr<GeometryCollection::Facades::FTetrahedralBindings> StreamlineBindings;
		TUniquePtr<GeometryCollection::Facades::FTetrahedralBindings::Evaluator> StreamlineEvaluator;
	};
} // namespace Chaos
