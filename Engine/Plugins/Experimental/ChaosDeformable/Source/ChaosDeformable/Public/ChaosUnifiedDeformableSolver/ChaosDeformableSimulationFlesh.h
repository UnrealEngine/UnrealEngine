// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"

namespace Chaos
{
	// Flesh simulation node
	class FDeformableSimulationFlesh: public FDeformableSimulationBase
	{
	public:

		CHAOSDEFORMABLE_API FDeformableSimulationFlesh(
			FDeformableSimulationConfig* InConfig,
			FSimulationMeshBase* InMesh,
			TArray<FDeformableSimulationCollider*>&& InColliders,
			uint32 InGroupId);
		CHAOSDEFORMABLE_API virtual ~FDeformableSimulationFlesh() override;

		// ---- Node property getters/setters
		CHAOSDEFORMABLE_API void SetMesh(FSimulationMeshBase* InMesh);

		// ---- Debugging/visualization functions
		// Return number of LOD data
		CHAOSDEFORMABLE_API virtual int32 GetNumLODData() const override;

		// ---- Solver interface ----
		CHAOSDEFORMABLE_API virtual void PreSimulate() override;
		CHAOSDEFORMABLE_API virtual void PushFrameInputs(const Softs::FUnifiedDeformableInputBuffer& Buffer) override;

	private:
		// Component->solver-local transform (mesh component space remapped into the solver's local space), shared by the start pose, UpdateAnimationInput and PreSimulate.
		CHAOSDEFORMABLE_API FTransform3f ComputeComponentToLocalSpace() const;

		CHAOSDEFORMABLE_API virtual int32 GetNumParticles(int32 InLODIndex) const override;
		CHAOSDEFORMABLE_API virtual int32 GetParticleRangeId(int32 InLODIndex) const override;
		CHAOSDEFORMABLE_API virtual const FTriangleMesh& GetTriangleMesh() const override;
		CHAOSDEFORMABLE_API virtual const FTriangleMesh* GetTriangleMesh(int32 InLODIndex) const override;
		virtual void AddLODData() override;
		CHAOSDEFORMABLE_API virtual void RemoveLODData() override;

		// ---- Update hooks ----
		virtual void UpdateAnimationInput(int32 PrevLODIndex) override;
		virtual void UpdateLOD(int32 PrevLODIndex) override;
		virtual void UpdateConstraints(const Softs::FCollectionPropertyFacade& ConfigProperties) override;
		virtual void UpdateNormals() override;
		// Flesh keeps all the reference motion as inertia, like the world space ChaosFlesh simulation did
		virtual float GetDefaultVelocityScale() const override { return 1.f; }
		// No global damping on flesh unless authored
		virtual float GetDefaultDampingCoefficient() const override { return 0.f; }
		// ---- End of the Update hooks ----

		struct FLODDataFlesh;
		TArray<TUniquePtr<FLODDataFlesh>> LODData;
	};
} // namespace Chaos
