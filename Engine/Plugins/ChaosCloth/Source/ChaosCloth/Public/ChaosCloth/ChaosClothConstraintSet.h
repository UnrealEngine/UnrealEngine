// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "Chaos/PBDExtremeDeformationConstraints.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointer.h"

#define UE_API CHAOSCLOTH_API

struct FManagedArrayCollection;

namespace Chaos
{
	class FTriangleMesh;
	struct FClothingPatternData;
	struct FClothingAccessoryMeshData;

	namespace Softs
	{
		class FCollectionPropertyConstFacade;
	}

	// Particles a cloth constraint is created on: a particle range (FEvolution, FDeformableEvolution) or an offset into the PBD evolution particles
	struct FClothConstraintParticles
	{
		explicit FClothConstraintParticles(Softs::FSolverParticlesRange& InRange, int32 InNumParticles)
			: Range(&InRange), NumParticles(InNumParticles)
		{
		}

		FClothConstraintParticles(Softs::FSolverParticles& InParticles, int32 InParticleOffset, int32 InNumParticles)
			: Particles(&InParticles), ParticleOffset(InParticleOffset), NumParticles(InNumParticles)
		{
		}

		template<typename ConstraintType, typename... ArgTypes>
		TSharedPtr<ConstraintType> MakeConstraint(ArgTypes&&... Args) const
		{
			if (Range)
			{
				return MakeShared<ConstraintType>(*Range, Forward<ArgTypes>(Args)...);
			}
			return MakeShared<ConstraintType>(*Particles, ParticleOffset, NumParticles, Forward<ArgTypes>(Args)...);
		}

		Softs::FSolverParticlesRange* const Range = nullptr;
		Softs::FSolverParticles* const Particles = nullptr;
		const int32 ParticleOffset = 0;
		const int32 NumParticles = 0;
	};

	// Constraints shared by the cloth solver and the unified deformable solver cloth pieces, with their creation, per frame update and rule counts
	struct FClothConstraintSet
	{
		UE_API FClothConstraintSet();
		UE_API ~FClothConstraintSet();

		UE_API void CreateBendingConstraints(
			const FClothConstraintParticles& InParticles,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FTriangleMesh& TriangleMesh,
			const FClothingPatternData* PatternData);
		UE_API void CreateExtremeDeformationConstraints(
			const FClothConstraintParticles& InParticles,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TMap<FString, const TSet<int32>*>& VertexSets,
			const FTriangleMesh& TriangleMesh);
		UE_API void CreateAreaConstraints(
			const FClothConstraintParticles& InParticles,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FTriangleMesh& TriangleMesh,
			const FClothingPatternData* PatternData);
		UE_API void CreateLongRangeConstraints(
			const FClothConstraintParticles& InParticles,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TArray<TConstArrayView<TTuple<int32, int32, FRealSingle>>>& Tethers,
			Softs::FSolverReal MeshScale);
		UE_API void CreateMaxDistanceConstraints(
			const FClothConstraintParticles& InParticles,
			const TArray<Softs::FSolverVec3>& AnimationPositions,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			Softs::FSolverReal MeshScale);
		UE_API void CreateBackstopConstraints(
			const FClothConstraintParticles& InParticles,
			const TArray<Softs::FSolverVec3>& AnimationPositions,
			const TArray<Softs::FSolverVec3>& AnimationNormals,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			Softs::FSolverReal MeshScale,
			const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes);
		UE_API void CreateAnimDriveConstraints(
			const FClothConstraintParticles& InParticles,
			const TArray<Softs::FSolverVec3>& AnimationPositions,
			const TArray<Softs::FSolverVec3>& AnimationVelocities,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps);
		/** Range particles only. */
		UE_API void CreateVelocityAndPressureField(
			const FClothConstraintParticles& InParticles,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FTriangleMesh& TriangleMesh);
		/** Range particles only. */
		UE_API void CreateClothClothConstraints(
			const FClothConstraintParticles& InParticles,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection);

		/**
		 * Update the properties of the constraints in this set. The point based wind model is provided by the owner's external forces.
		 * With accessory meshes, a change of an animatable backstop mesh name moves the backstop onto that accessory mesh, or onto the animation mesh when none matches.
		 */
		UE_API void UpdateConstraintSet(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TMap<FString, const TSet<int32>*>& VertexSets,
			const TMap<FString, const TSet<int32>*>& FaceSets,
			const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
			Softs::FSolverReal MeshScale,
			Softs::FSolverReal MaxDistancesScale,
			const FRotation3& LocalSpaceRotation,
			const FRotation3& ReferenceSpaceRotation,
			bool bUsePointBasedWindModel,
			const TArray<Softs::FSolverVec3>& AnimationPositions,
			const TArray<Softs::FSolverVec3>& AnimationNormals,
			const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes);

		UE_API void ResetRestLengths(
			const TConstArrayView<Softs::FSolverVec3>& NewRestLengthPositions,
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps);

		TSharedPtr<Softs::FPBDEdgeSpringConstraints> EdgeConstraints;
		TSharedPtr<Softs::FXPBDEdgeSpringConstraints> XEdgeConstraints;
		TSharedPtr<Softs::FXPBDStretchBiasElementConstraints> XStretchBiasConstraints;
		TSharedPtr<Softs::FXPBDAnisotropicSpringConstraints> XAnisoSpringConstraints;
		TSharedPtr<Softs::FPBDBendingSpringConstraints> BendingConstraints;
		TSharedPtr<Softs::FXPBDBendingSpringConstraints> XBendingConstraints;
		TSharedPtr<Softs::FPBDBendingConstraints> BendingElementConstraints;
		TSharedPtr<Softs::FXPBDBendingConstraints> XBendingElementConstraints;
		TSharedPtr<Softs::FXPBDAnisotropicBendingConstraints> XAnisoBendingElementConstraints;
		TSharedPtr<Softs::FPBDAreaSpringConstraints> AreaConstraints;
		TSharedPtr<Softs::FXPBDAreaSpringConstraints> XAreaConstraints;
		TSharedPtr<Softs::FPBDLongRangeConstraints> LongRangeConstraints;
		TSharedPtr<Softs::FPBDSphericalConstraint> MaximumDistanceConstraints;
		TSharedPtr<Softs::FPBDSphericalBackstopConstraint> BackstopConstraints;
		TSharedPtr<Softs::FPBDAnimDriveConstraint> AnimDriveConstraints;
		TSharedPtr<Softs::FPBDTriangleMeshCollisions> SelfCollisionInit;
		TSharedPtr<Softs::FPBDCollisionSpringConstraints> SelfCollisionConstraints;
		TSharedPtr<Softs::FPBDTriangleMeshIntersections> SelfIntersectionConstraints;
		TSharedPtr<Softs::FPBDSelfCollisionSphereConstraints> SelfCollisionSphereConstraints;
		TSharedPtr<Softs::FPBDExtremeDeformationConstraints> ExtremeDeformationConstraints;
		TSharedPtr<Softs::FVelocityAndPressureField> VelocityAndPressureField;
		TSharedPtr<Softs::FPBDSkinnedTriangleMeshCollisionConstraints> SkinnedTriangleCollisionsConstraint;
		TArray<TSharedPtr<Softs::FXPBDVertexConstraints>> ClothVertexSpringConstraints;
		TArray<TSharedPtr<Softs::FXPBDVertexFaceConstraints>> ClothVertexFaceSpringConstraints;
		TArray<TSharedPtr<Softs::FXPBDFaceConstraints>> ClothFaceSpringConstraints;
		TArray<TSharedPtr<Softs::FPBDVertexFaceRepulsionConstraints>> RepulsionConstraints;

		// Mesh the backstop constraint pushes against: the animation mesh (global particle indexation) or a backstop accessory mesh (local indexation)
		const TArray<Softs::FSolverVec3>* BackstopMeshPositions = nullptr;
		const TArray<Softs::FSolverVec3>* BackstopMeshNormals = nullptr;
		bool bBackstopMeshUseGlobalIndexation = true;

		Softs::FSolverVec3 SolverWindVelocity = Softs::FSolverVec3(0.f);  // Set from solver and added to wind from the config

		// Rule counts used by the cloth solver to allocate its evolution rules
		int32 NumConstraintInits = 0;
		int32 NumConstraintRules = 0;
		int32 NumPostCollisionConstraintRules = 0;
		int32 NumPostprocessingConstraintRules = 0;
		int32 NumPreSubstepInits = 0;
		int32 NumExternalForceRules = 0;
		int32 NumPreSubstepConstraintRules = 0;
		int32 NumCollisionConstraintRules = 0;
		int32 NumUpdateLinearSystemRules = 0;
		int32 NumUpdateLinearSystemCollisionsRules = 0;
	};
} // namespace Chaos

#undef UE_API
