// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosUnifiedDeformableSolver/ChaosDeformableSoftBodyConstraints.h"
#include "Chaos/PBDLongRangeConstraints.h"
#include "Chaos/PBDCollisionSpringConstraintsBase.h"
#include "Chaos/XPBDPlanarConstraints.h"
#include "Chaos/Deformable/GaussSeidelCorotatedCodimensionalConstraints.h"
#include "Chaos/PBDExtremeDeformationConstraints.h"
#include "ChaosCloth/ChaosClothConstraintSet.h"

struct FManagedArrayCollection;

namespace Chaos
{
	struct FClothingPatternData;
	struct FClothingAccessoryMeshData;

	namespace Softs
	{
		struct FGaussSeidelSpringConstraints;
		class FGaussSeidelParticleSphereRepulsionConstraints;
	}

	class FDeformableClothConstraints: public FDeformableSoftBodyConstraints, private FClothConstraintSet
	{
	public:
		FDeformableClothConstraints();

		inline static Softs::EDeformableType Type = Softs::EDeformableType::Cloth;

		// ---- Solver interface ----
		void Initialize(
			Softs::FDeformableEvolution* InEvolution,
			FPerSolverFieldSystem* InPerSolverField,
			const TArray<Softs::FSolverVec3>& InInterpolatedAnimationPositions,
			const TArray<Softs::FSolverVec3>& InInterpolatedAnimationNormals,
			const TArray<Softs::FSolverVec3>& InAnimationVelocities,
			const TArray<Softs::FSolverVec3>& InNormals,
			const TArray<Softs::FSolverRigidTransform3>& InLastSubframeCollisionTransformsCCD,
			TArray<bool>& InCollisionParticleCollided,
			TArray<Softs::FSolverVec3>& InCollisionContacts,
			TArray<Softs::FSolverVec3>& InCollisionNormals,
			TArray<Softs::FSolverReal>& InCollisionPhis,
			int32 InParticleRangeId);

		virtual void UpdateFromSolver(const Softs::FSolverVec3& SolverGravity, bool bPerClothGravityOverrideEnabled,
			const Softs::FSolverVec3& FictitiousAngularVelocity, const Softs::FSolverVec3& ReferenceSpaceLocation,
			const Softs::FSolverVec3& SolverWindVelocity, const Softs::FSolverReal LegacyWindAdaptation) override;

		void SetSkipSelfCollisionInit(bool bValue) { bSkipSelfCollisionInit = bValue; }

		virtual void OnCollisionRangeRemoved(int32 CollisionRangeId) override;

		virtual void ReseedTransientConstraints() override;

		virtual Softs::EDeformableType GetDeformableType() const override { return Type; };
		// ---- End of Solver interface ----

		// ---- Cloth interface ----
		void AddRules(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const FTriangleMesh& TriangleMesh,
			const FClothingPatternData* PatternData,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TMap<FString, const TSet<int32>*>& VertexSets,
			const TMap<FString, const TSet<int32>*>& FaceSets,
			const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
			const TArray<TConstArrayView<TTuple<int32, int32, FRealSingle>>>& Tethers,
			Softs::FSolverReal MeshScale,
			bool bEnabled,
			const TArray<const FClothComplexColliders*>& ComplexColliders = TArray<const FClothComplexColliders*>(),
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection = TSharedPtr<const FManagedArrayCollection>(),
			const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes = nullptr);

		void Update(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TMap<FString, const TSet<int32>*>& VertexSets,
			const TMap<FString, const TSet<int32>*>& FaceSets,
			const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
			Softs::FSolverReal MeshScale,
			const TMap<FName, FClothingAccessoryMeshData>& AccessoryMeshes,
			Softs::FSolverReal MaxDistancesScale = (Softs::FSolverReal)1.,
			const FRotation3& LocalSpaceRotation = FRotation3::Identity,
			const FRotation3& ReferenceSpaceRotation = FRotation3::Identity);

		using FClothConstraintSet::ResetRestLengths;
		// ---- End of Cloth interface ----

		// ---- Debug functions ----
#if CHAOS_DEBUG_DRAW
		virtual void DebugDraw(EDeformableDebugDraw DebugDrawType, const Softs::FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const override;
#endif
		const TSharedPtr<Softs::FPBDEdgeSpringConstraints>& GetEdgeSpringConstraints() const { return EdgeConstraints; }
		const TSharedPtr<Softs::FXPBDEdgeSpringConstraints>& GetXEdgeSpringConstraints() const { return XEdgeConstraints; }
		const TSharedPtr<Softs::FXPBDStretchBiasElementConstraints>& GetXStretchBiasConstraints() const { return XStretchBiasConstraints; }
		const TSharedPtr<Softs::FXPBDAnisotropicSpringConstraints>& GetXAnisoSpringConstraints() const { return XAnisoSpringConstraints; }
		const TSharedPtr<Softs::FPBDBendingSpringConstraints>& GetBendingSpringConstraints() const { return BendingConstraints; }
		const TSharedPtr<Softs::FXPBDBendingSpringConstraints>& GetXBendingSpringConstraints() const { return XBendingConstraints; }
		const TSharedPtr<Softs::FPBDBendingConstraints>& GetBendingElementConstraints() const { return BendingElementConstraints; }
		const TSharedPtr<Softs::FXPBDBendingConstraints>& GetXBendingElementConstraints() const { return XBendingElementConstraints; }
		const TSharedPtr<Softs::FXPBDAnisotropicBendingConstraints>& GetXAnisoBendingElementConstraints() const { return XAnisoBendingElementConstraints; }
		const TSharedPtr<Softs::FPBDExtremeDeformationConstraints>& GetExtremeDeformationConstraints() const { return ExtremeDeformationConstraints; }
		const TSharedPtr<Softs::FPBDAreaSpringConstraints>& GetAreaSpringConstraints() const { return AreaConstraints; }
		const TSharedPtr<Softs::FXPBDAreaSpringConstraints>& GetXAreaSpringConstraints() const { return XAreaConstraints; }
		const TSharedPtr<Softs::FPBDLongRangeConstraints>& GetLongRangeConstraints() const { return LongRangeConstraints; }
		const TSharedPtr<Softs::FPBDSphericalConstraint>& GetMaximumDistanceConstraints() const { return MaximumDistanceConstraints; }
		const TSharedPtr<Softs::FPBDSphericalBackstopConstraint>& GetBackstopConstraints() const { return BackstopConstraints; }
		const TSharedPtr<Softs::FPBDAnimDriveConstraint>& GetAnimDriveConstraints() const { return AnimDriveConstraints; }
		const TSharedPtr<Softs::FPBDCollisionSpringConstraints>& GetSelfCollisionConstraints() const { return SelfCollisionConstraints; }
		const TSharedPtr<Softs::FPBDTriangleMeshIntersections>& GetSelfIntersectionConstraints() const { return SelfIntersectionConstraints; }
		const TSharedPtr<Softs::FPBDTriangleMeshCollisions>& GetSelfCollisionInit() const { return SelfCollisionInit; }
		const TSharedPtr<Softs::FPBDSelfCollisionSphereConstraints>& GetSelfCollisionSphereConstraints() const { return SelfCollisionSphereConstraints; }
		const TSharedPtr<Softs::FVelocityAndPressureField>& GetVelocityAndPressureField() const { return VelocityAndPressureField; }
		const TSharedPtr<Softs::FPBDSkinnedTriangleMeshCollisionConstraints>& GetSkinnedTriangleCollisionsConstraint() const { return SkinnedTriangleCollisionsConstraint; }
		const TArray<TSharedPtr<Softs::FXPBDVertexConstraints>>& GetClothVertexSpringConstraints() const { return ClothVertexSpringConstraints; };
		const TArray<TSharedPtr<Softs::FXPBDVertexFaceConstraints>>& GetClothVertexFaceSpringConstraints() const { return ClothVertexFaceSpringConstraints; }
		const TArray<TSharedPtr<Softs::FXPBDFaceConstraints>>& GetClothFaceSpringConstraints() const { return ClothFaceSpringConstraints; }
		const TArray<TSharedPtr<Softs::FPBDVertexFaceRepulsionConstraints>>& GetRepulsionConstraints() const { return RepulsionConstraints; }
		const TSharedPtr<Softs::FGaussSeidelSpringConstraints>& GetGSSpringConstraints() const { return GSSpringConstraints; }
		const TSharedPtr<Softs::FGaussSeidelCorotatedTriangleConstraints>& GetGSCorotatedCodimensionalConstraint() const { return GSCorotatedCodimensionalConstraint; }
		const TSharedPtr<Softs::FGaussSeidelParticleSphereRepulsionConstraints>& GetGSSphereRepulsionConstraints() const { return GSSphereRepulsionConstraints; }
		// ---- End of debug functions ----

	private:
		void RegisterGSSphereRepulsionTransientRule();
		void AddGSSphereRepulsionTransientTopology(bool bInitColor);

		void CreateSelfCollisionConstraints(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TMap<FString, const TSet<int32>*>& VertexSets,
			const TMap<FString, const TSet<int32>*>& FaceSets,
			const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
			const FTriangleMesh& TriangleMesh);
		void CreateStretchConstraints(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FTriangleMesh& TriangleMesh,
			const FClothingPatternData* PatternData,
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection,
			Softs::FSolverReal MeshScale);
		virtual void CreateCollisionConstraint(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			Softs::FSolverReal MeshScale,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TArray<const FClothComplexColliders*>& ComplexColliders) override;
		// Consolidates spring-shaped models (edge and anisotropic stretch springs, bending springs, area springs, embedded cloth-cloth stitching) into one GS spring constraint, harvesting topology and stiffness from the constructed constraints.
		void CreateGSSpringConstraints();

		virtual void CreatePBDRules() override;
		virtual void CreateGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties) override;

		// Registration helpers shared between CreatePBDRules and CreateGSRules.
		// The two call lists form the PBD/GS parity table, except the long range rule which is PBD only.
		void RegisterForceRules();
		void RegisterCollisionRules();
		void RegisterMaxDistanceRule();
		void RegisterBackstopRule();
		void RegisterLongRangeRule();
		void RegisterSelfCollisionRules();

		// Registers the XPBD-style property/init lambda for a constraint; bInitParticles selects the Init(Particles) overload.
		template<bool bInitParticles = false, typename ConstraintType>
		void AddXPBDParallelInitRule(ConstraintType* const Constraint);
		// Registers the PBD-style property update lambda for a constraint (no per-substep Init).
		template<typename ConstraintType>
		void AddPBDParallelInitRule(ConstraintType* const Constraint);

		TSharedPtr<Softs::FGaussSeidelCorotatedTriangleConstraints> GSCorotatedCodimensionalConstraint;
		TSharedPtr<Softs::FGaussSeidelSpringConstraints> GSSpringConstraints;
		TSharedPtr<Softs::FGaussSeidelParticleSphereRepulsionConstraints> GSSphereRepulsionConstraints;
		// Authored [0,1] sphere self-collision stiffness fraction, converted to an effective stiffness per substep because the mapping depends on Dt.
		Softs::FSolverReal GSSphereRepulsionStiffnessFraction = (Softs::FSolverReal)0.;
		TArray<int32> GSSphereRepulsionSurfaceVertices;
		// Per-particle identity so the repulsion update's same-component filter never rejects pairs within this single cloth.
		TArray<int32> GSSphereRepulsionComponentIndex;

		const TArray<Softs::FSolverVec3>* AnimationPositions;
		const TArray<Softs::FSolverVec3>* AnimationNormals;
		const TArray<Softs::FSolverVec3>* AnimationVelocities;

		int32 ParticleOffset;
		int32 NumParticles;

		bool bSkipSelfCollisionInit = false;

		FPerSolverFieldSystem* PerSolverField;
	};
} // namespace Chaos
