// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosClothConstraintSet.h"
#include "ChaosCloth/ChaosClothingAccessoryMeshData.h"
#include "ChaosCloth/ChaosClothingPatternData.h"
#include "ChaosCloth/ChaosClothingSimulationConfig.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDAnimDriveConstraint.h"
#include "Chaos/PBDBendingConstraints.h"
#include "Chaos/PBDCollisionSpringConstraints.h"
#include "Chaos/PBDExtremeDeformationConstraints.h"
#include "Chaos/PBDKinematicTriangleMeshCollisions.h"
#include "Chaos/PBDLongRangeConstraints.h"
#include "Chaos/PBDSelfCollisionSphereConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/PBDTriangleMeshCollisions.h"
#include "Chaos/PBDTriangleMeshIntersections.h"
#include "Chaos/PBDUnilateralTetConstraints.h"
#include "Chaos/PBDAxialSpringConstraints.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/VelocityField.h"
#include "Chaos/XPBDAnisotropicBendingConstraints.h"
#include "Chaos/XPBDAnisotropicSpringConstraints.h"
#include "Chaos/XPBDAxialSpringConstraints.h"
#include "Chaos/XPBDBendingConstraints.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "Chaos/XPBDSpringConstraints.h"
#include "Chaos/XPBDStretchBiasElementConstraints.h"
#include "HAL/IConsoleManager.h"

namespace Chaos
{
namespace ClothingSimulationClothConsoleVariables
{
	// Defined in ChaosClothingSimulationCloth.cpp
	extern TAutoConsoleVariable<bool> CVarLegacyDisablesAccurateWind;
}

namespace ClothConstraintSet::Private
{
	// Bind the backstop to the accessory mesh named by the backstop mesh name property, or to the animation mesh
	void BindBackstopMesh(
		FClothConstraintSet& ConstraintSet,
		const Softs::FCollectionPropertyConstFacade& ConfigProperties,
		const TArray<Softs::FSolverVec3>& AnimationPositions,
		const TArray<Softs::FSolverVec3>& AnimationNormals,
		const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes)
	{
		const FName BackstopMeshName(*Softs::FPBDSphericalBackstopConstraint::GetBackstopMeshNameString(ConfigProperties, TEXT("")), FNAME_Find);  // Unknown names are not added to the name table
		const FClothingAccessoryMeshData* const BackstopMesh = AccessoryMeshes && !BackstopMeshName.IsNone() ?
			AccessoryMeshes->Find(BackstopMeshName) :
			nullptr;
		ConstraintSet.BackstopMeshPositions = BackstopMesh ? &BackstopMesh->GetInterpolatedAnimationPositions() : &AnimationPositions;
		ConstraintSet.BackstopMeshNormals = BackstopMesh ? &BackstopMesh->GetInterpolatedAnimationNormals() : &AnimationNormals;
		ConstraintSet.bBackstopMeshUseGlobalIndexation = !BackstopMesh;  // Accessory meshes only hold this cloth's particles
		ConstraintSet.BackstopConstraints->SetAnimationMesh(*ConstraintSet.BackstopMeshPositions, *ConstraintSet.BackstopMeshNormals, ConstraintSet.bBackstopMeshUseGlobalIndexation);
	}
}

FClothConstraintSet::FClothConstraintSet() = default;
FClothConstraintSet::~FClothConstraintSet() = default;

void FClothConstraintSet::CreateBendingConstraints(
	const FClothConstraintParticles& InParticles,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const FTriangleMesh& TriangleMesh,
	const FClothingPatternData* PatternData)
{
	if (PatternData && PatternData->PatternPositions.Num() && Softs::FXPBDAnisotropicBendingConstraints::IsEnabled(ConfigProperties))
	{
		XAnisoBendingElementConstraints = InParticles.MakeConstraint<Softs::FXPBDAnisotropicBendingConstraints>(
			TriangleMesh,
			PatternData->WeldedFaceVertexPatternPositions,
			WeightMaps,
			ConfigProperties);

		++NumConstraintInits;  // Uses init to update the property tables
		++NumConstraintRules;
	}
	else if (Softs::FXPBDBendingConstraints::IsEnabled(ConfigProperties))
	{
		TArray<Chaos::TVec4<int32>> BendingElements = TriangleMesh.GetUniqueAdjacentElements();

		XBendingElementConstraints = InParticles.MakeConstraint<Softs::FXPBDBendingConstraints>(
			MoveTemp(BendingElements),
			WeightMaps,
			ConfigProperties);

		++NumConstraintInits;  // Uses init to update the property tables
		++NumConstraintRules;
	}
	else if (Softs::FPBDBendingConstraints::IsEnabled(ConfigProperties))
	{
		TArray<Chaos::TVec4<int32>> BendingElements = TriangleMesh.GetUniqueAdjacentElements();

		BendingElementConstraints = InParticles.MakeConstraint<Softs::FPBDBendingConstraints>(
			MoveTemp(BendingElements),
			WeightMaps,
			ConfigProperties,
			/*bTrimKinematicConstraints =*/ true);

		++NumConstraintInits;  // Uses init to update the property tables
		++NumConstraintRules;
	}
	else if (Softs::FXPBDBendingSpringConstraints::IsEnabled(ConfigProperties))
	{
		const TArray<Chaos::TVec2<int32>> CrossEdges = TriangleMesh.GetUniqueAdjacentPoints();

		XBendingConstraints = InParticles.MakeConstraint<Softs::FXPBDBendingSpringConstraints>(
			CrossEdges,
			WeightMaps,
			ConfigProperties);

		if (InParticles.Range)
		{
			++NumUpdateLinearSystemRules;
		}
		++NumConstraintInits;
		++NumConstraintRules;
	}
	else if (Softs::FPBDBendingSpringConstraints::IsEnabled(ConfigProperties))
	{
		const TArray<Chaos::TVec2<int32>> CrossEdges = TriangleMesh.GetUniqueAdjacentPoints();

		BendingConstraints = InParticles.MakeConstraint<Softs::FPBDBendingSpringConstraints>(
			CrossEdges,
			WeightMaps,
			ConfigProperties,
			/*bTrimKinematicConstraints =*/ true);

		++NumConstraintInits;  // Uses init to update the property tables
		++NumConstraintRules;
	}
}

void FClothConstraintSet::CreateExtremeDeformationConstraints(
	const FClothConstraintParticles& InParticles,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TMap<FString, const TSet<int32>*>& VertexSets,
	const FTriangleMesh& TriangleMesh)
{
	if (Softs::FPBDExtremeDeformationConstraints::IsEnabled(ConfigProperties))
	{
		const TArray<Chaos::TVec2<int32>> CrossEdges = TriangleMesh.GetUniqueAdjacentPoints();

		ExtremeDeformationConstraints = InParticles.MakeConstraint<Softs::FPBDExtremeDeformationConstraints>(
			CrossEdges,
			WeightMaps,
			VertexSets,
			ConfigProperties,
			/*bTrimKinematicConstraints =*/ true);
		//No ConstraintInits or ConstraintRules
	}
}

void FClothConstraintSet::CreateAreaConstraints(
	const FClothConstraintParticles& InParticles,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const FTriangleMesh& TriangleMesh,
	const FClothingPatternData* PatternData)
{
	if (Softs::FXPBDAreaSpringConstraints::IsEnabled(ConfigProperties))
	{
		XAreaConstraints = InParticles.MakeConstraint<Softs::FXPBDAreaSpringConstraints>(
			TriangleMesh.GetSurfaceElements(),
			WeightMaps,
			ConfigProperties,
			/*bTrimKinematicConstraints =*/ true);

		++NumConstraintInits;
		++NumConstraintRules;
	}
	else if (Softs::FPBDAreaSpringConstraints::IsEnabled(ConfigProperties))
	{
		if (InParticles.Range && PatternData && PatternData->PatternPositions.Num())
		{
			AreaConstraints = MakeShared<Softs::FPBDAreaSpringConstraints>(
				*InParticles.Range,
				TriangleMesh,
				PatternData->WeldedFaceVertexPatternPositions,
				WeightMaps,
				ConfigProperties,
				/*bTrimKinematicConstraints =*/ true);
		}
		else
		{
			AreaConstraints = InParticles.MakeConstraint<Softs::FPBDAreaSpringConstraints>(
				TriangleMesh.GetSurfaceElements(),
				WeightMaps,
				ConfigProperties,
				/*bTrimKinematicConstraints =*/ true);
		}

		++NumConstraintInits;  // Uses init to update the property tables
		++NumConstraintRules;
	}
}

void FClothConstraintSet::CreateLongRangeConstraints(
	const FClothConstraintParticles& InParticles,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TArray<TConstArrayView<TTuple<int32, int32, FRealSingle>>>& Tethers,
	Softs::FSolverReal MeshScale)
{
	if (Softs::FPBDLongRangeConstraints::IsEnabled(ConfigProperties))
	{
		//  Now that we're only doing a single iteration of Long range constraints, and they're more of a fake constraint to jump start our initial guess, it's not clear that using XPBD makes sense here.
		LongRangeConstraints = InParticles.MakeConstraint<Softs::FPBDLongRangeConstraints>(
			Tethers,
			WeightMaps,
			ConfigProperties,
			MeshScale);

		if (InParticles.Range)
		{
			++NumPreSubstepConstraintRules;
		}
		else
		{
			++NumConstraintInits;
		}
	}
}

void FClothConstraintSet::CreateMaxDistanceConstraints(
	const FClothConstraintParticles& InParticles,
	const TArray<Softs::FSolverVec3>& AnimationPositions,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	Softs::FSolverReal MeshScale)
{
	if (ConfigProperties.GetValue(FClothingSimulationConfig::UseLegacyConfigName, false))
	{
		FString MaxDistanceString = TEXT("MaxDistance");
		MaxDistanceString = Softs::FPBDSphericalConstraint::GetMaxDistanceString(ConfigProperties, MaxDistanceString);  // Uses the same string for both the default weight map name and the property name
		const TConstArrayView<FRealSingle> MaxDistances = WeightMaps.FindRef(MaxDistanceString);
		if (MaxDistances.Num() != InParticles.NumParticles)
		{
			return;  // Legacy configs disable the constraint when the weight map is missing
		}
	}

	if (Softs::FPBDSphericalConstraint::IsEnabled(ConfigProperties))
	{
		MaximumDistanceConstraints = MakeShared<Softs::FPBDSphericalConstraint>(
			InParticles.ParticleOffset,
			InParticles.NumParticles,
			AnimationPositions,
			WeightMaps,
			ConfigProperties,
			MeshScale);

		++NumConstraintRules;
	}
}

void FClothConstraintSet::CreateBackstopConstraints(
	const FClothConstraintParticles& InParticles,
	const TArray<Softs::FSolverVec3>& AnimationPositions,
	const TArray<Softs::FSolverVec3>& AnimationNormals,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	Softs::FSolverReal MeshScale,
	const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes)
{
	const int32 NumParticles = InParticles.NumParticles;
	if (ConfigProperties.GetValue(FClothingSimulationConfig::UseLegacyConfigName, false))
	{
		FString BackstopRadiusString = TEXT("BackstopRadius");
		FString BackstopDistanceString = TEXT("BackstopDistance");
		BackstopRadiusString = Softs::FPBDSphericalBackstopConstraint::GetBackstopRadiusString(ConfigProperties, BackstopRadiusString);        // Uses the same string for both the default weight map name and the property name
		BackstopDistanceString = Softs::FPBDSphericalBackstopConstraint::GetBackstopDistanceString(ConfigProperties, BackstopDistanceString);  //
		const TConstArrayView<FRealSingle> BackstopRadiuses = WeightMaps.FindRef(BackstopRadiusString);
		const TConstArrayView<FRealSingle> BackstopDistances = WeightMaps.FindRef(BackstopDistanceString);

		if (BackstopRadiuses.Num() != NumParticles || BackstopDistances.Num() != NumParticles)
		{
			return;  // Legacy configs disable the constraint when the weight maps are missing
		}
	}

	if (Softs::FPBDSphericalBackstopConstraint::IsEnabled(ConfigProperties))
	{
		BackstopConstraints = MakeShared<Softs::FPBDSphericalBackstopConstraint>(
			InParticles.ParticleOffset,
			NumParticles,
			AnimationPositions,
			AnimationNormals,
			WeightMaps,
			ConfigProperties,
			MeshScale);
		ClothConstraintSet::Private::BindBackstopMesh(*this, ConfigProperties, AnimationPositions, AnimationNormals, AccessoryMeshes);

		++NumConstraintRules;
	}
}

void FClothConstraintSet::CreateAnimDriveConstraints(
	const FClothConstraintParticles& InParticles,
	const TArray<Softs::FSolverVec3>& AnimationPositions,
	const TArray<Softs::FSolverVec3>& AnimationVelocities,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps)
{
	if (Softs::FPBDAnimDriveConstraint::IsEnabled(ConfigProperties))
	{
		AnimDriveConstraints = MakeShared<Softs::FPBDAnimDriveConstraint>(
			InParticles.ParticleOffset,
			InParticles.NumParticles,
			AnimationPositions,
			AnimationVelocities,
			WeightMaps,
			ConfigProperties);

		++NumConstraintInits;  // Uses init to update the property tables
		++NumConstraintRules;
	}
}

void FClothConstraintSet::CreateVelocityAndPressureField(
	const FClothConstraintParticles& InParticles,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const FTriangleMesh& TriangleMesh)
{
	check(InParticles.Range);

	// Always create velocity field--we allow turning it on via blueprints
	constexpr Softs::FSolverReal WorldScale = (Softs::FSolverReal)100.;
	VelocityAndPressureField = MakeShared<Softs::FVelocityAndPressureField>(
		*InParticles.Range,
		&TriangleMesh,
		ConfigProperties,
		WeightMaps,
		WorldScale
		);
	++NumExternalForceRules;
}

void FClothConstraintSet::CreateClothClothConstraints(
	const FClothConstraintParticles& InParticles,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	if (!ManagedArrayCollection)
	{
		return;
	}
	check(InParticles.Range);
	Softs::FSolverParticlesRange& Particles = *InParticles.Range;

	const Softs::FEmbeddedSpringFacade SpringFacade(*ManagedArrayCollection, FName("SimVertices3D"));
	for (int32 ConstraintIndex = 0; ConstraintIndex < SpringFacade.GetNumSpringConstraints(); ++ConstraintIndex)
	{
		const Softs::FEmbeddedSpringConstraintFacade SpringConstraintFacade = SpringFacade.GetSpringConstraintConst(ConstraintIndex);
		if (SpringConstraintFacade.IsValid())
		{
			const FUintVector2 EndPoints = SpringConstraintFacade.GetConstraintEndPointNumIndices();
			const FString& ConstraintName = SpringConstraintFacade.GetConstraintName();
			if (EndPoints == FUintVector2(1, 1))
			{
				if (Softs::FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, Softs::FXPBDVertexConstraints::ConstraintNameBase))
				{
					if (Softs::FXPBDVertexConstraints::IsEnabled(ConfigProperties, ConstraintName))
					{
						ClothVertexSpringConstraints.Emplace(MakeShared<Softs::FXPBDVertexConstraints>(
							Particles,
							WeightMaps,
							ConfigProperties,
							SpringConstraintFacade
						));
						++NumConstraintInits;
						++NumConstraintRules;
					}
				}
			}
			else if (EndPoints == FUintVector2(1, 3))
			{
				if (Softs::FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, Softs::FXPBDVertexFaceConstraints::ConstraintNameBase))
				{
					if (Softs::FXPBDVertexFaceConstraints::IsEnabled(ConfigProperties, ConstraintName))
					{
						ClothVertexFaceSpringConstraints.Emplace(MakeShared<Softs::FXPBDVertexFaceConstraints>(
							Particles,
							WeightMaps,
							ConfigProperties,
							SpringConstraintFacade
						));
						++NumConstraintInits;
						++NumConstraintRules;
					}
				}
				else if (Softs::FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, Softs::FPBDVertexFaceRepulsionConstraints::ConstraintNameBase))
				{
					if (Softs::FPBDVertexFaceRepulsionConstraints::IsEnabled(ConfigProperties, ConstraintName))
					{
						RepulsionConstraints.Emplace(MakeShared<Softs::FPBDVertexFaceRepulsionConstraints>(
							Particles,
							ConfigProperties,
							SpringConstraintFacade
						));
						++NumPostCollisionConstraintRules;
					}
				}
			}
			else if (EndPoints == FUintVector2(3, 3))
			{
				if (Softs::FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, Softs::FXPBDFaceConstraints::ConstraintNameBase))
				{
					if (Softs::FXPBDFaceConstraints::IsEnabled(ConfigProperties, ConstraintName))
					{
						ClothFaceSpringConstraints.Emplace(MakeShared<Softs::FXPBDFaceConstraints>(
							Particles,
							WeightMaps,
							ConfigProperties,
							SpringConstraintFacade
						));
						++NumConstraintInits;
						++NumConstraintRules;
					}
				}
			}
		}
	}
}

void FClothConstraintSet::UpdateConstraintSet(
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
	const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes)
{
	if (EdgeConstraints)
	{
		EdgeConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XEdgeConstraints)
	{
		XEdgeConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XStretchBiasConstraints)
	{
		XStretchBiasConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XAnisoSpringConstraints)
	{
		XAnisoSpringConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (BendingConstraints)
	{
		BendingConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XBendingConstraints)
	{
		XBendingConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (BendingElementConstraints)
	{
		BendingElementConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XBendingElementConstraints)
	{
		XBendingElementConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XAnisoBendingElementConstraints)
	{
		XAnisoBendingElementConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (ExtremeDeformationConstraints)
	{
		ExtremeDeformationConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (AreaConstraints)
	{
		AreaConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (XAreaConstraints)
	{
		XAreaConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	if (LongRangeConstraints)
	{
		LongRangeConstraints->SetProperties(ConfigProperties, WeightMaps, MeshScale);
	}
	if (MaximumDistanceConstraints)
	{
		MaximumDistanceConstraints->SetProperties(ConfigProperties, WeightMaps, MeshScale * MaxDistancesScale);
	}
	if (BackstopConstraints)
	{
		BackstopConstraints->SetProperties(ConfigProperties, WeightMaps, MeshScale);
		if (AccessoryMeshes &&
			Softs::FPBDSphericalBackstopConstraint::IsBackstopMeshNameAnimatable(ConfigProperties, false) &&
			ConfigProperties.IsStringDirty(Softs::FPBDSphericalBackstopConstraint::BackstopMeshNameName))
		{
			ClothConstraintSet::Private::BindBackstopMesh(*this, ConfigProperties, AnimationPositions, AnimationNormals, AccessoryMeshes);
		}
	}
	if (AnimDriveConstraints)
	{
		AnimDriveConstraints->SetProperties(ConfigProperties, WeightMaps);
	}
	for (const TSharedPtr<Softs::FXPBDVertexConstraints>& ClothVertexSpringConstraint : ClothVertexSpringConstraints)
	{
		ClothVertexSpringConstraint->SetProperties(ConfigProperties);
	}
	for (const TSharedPtr<Softs::FXPBDVertexFaceConstraints>& ClothVertexFaceSpringConstraint : ClothVertexFaceSpringConstraints)
	{
		ClothVertexFaceSpringConstraint->SetProperties(ConfigProperties);
	}
	for (const TSharedPtr<Softs::FXPBDFaceConstraints>& ClothFaceSpringConstraint : ClothFaceSpringConstraints)
	{
		ClothFaceSpringConstraint->SetProperties(ConfigProperties);
	}
	bool bSelfCollisionInitCollidableSubMeshWillRebuild = false;
	if (SelfCollisionInit)
	{
		SelfCollisionInit->SetProperties(ConfigProperties, FaceSets);
		bSelfCollisionInitCollidableSubMeshWillRebuild = SelfCollisionInit->GetCollidableSubMeshDirty();
	}
	if (SelfCollisionConstraints)
	{
		SelfCollisionConstraints->SetProperties(ConfigProperties, WeightMaps, FaceIntMaps);
		if (bSelfCollisionInitCollidableSubMeshWillRebuild)
		{
			// Kinematic collider indices will change on rebuild. Reset any existing constraints.
			SelfCollisionConstraints->ResetKinematicCollider();
		}
	}
	if (SelfCollisionSphereConstraints)
	{
		SelfCollisionSphereConstraints->SetProperties(ConfigProperties, VertexSets);
	}
	for (const TSharedPtr<Softs::FPBDVertexFaceRepulsionConstraints>& RepulsionConstraint : RepulsionConstraints)
	{
		RepulsionConstraint->SetProperties(ConfigProperties);
	}
	if (VelocityAndPressureField)
	{
		constexpr FSolverReal WorldScale = 100.f;
		const bool bPointBasedWindDisablesAccurateWind = ClothingSimulationClothConsoleVariables::CVarLegacyDisablesAccurateWind.GetValueOnAnyThread();
		const bool bEnableAerodynamics = !(bUsePointBasedWindModel && bPointBasedWindDisablesAccurateWind);
		VelocityAndPressureField->SetPropertiesAndWind(
			ConfigProperties,
			WeightMaps,
			WorldScale,
			bEnableAerodynamics,
			SolverWindVelocity,
			LocalSpaceRotation,
			ReferenceSpaceRotation
		);
	}
	if (SkinnedTriangleCollisionsConstraint)
	{
		SkinnedTriangleCollisionsConstraint->SetProperties(ConfigProperties, WeightMaps);
	}
}

void FClothConstraintSet::ResetRestLengths(
	const TConstArrayView<Softs::FSolverVec3>& NewRestLengthPositions,
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps)
{
	if (XStretchBiasConstraints)
	{
		// TODO. There is no way to create these from the cloth UI
	}
	if (XEdgeConstraints)
	{
		XEdgeConstraints->ResetRestLengths(NewRestLengthPositions);
	}
	if (EdgeConstraints)
	{
		EdgeConstraints->ResetRestLengths(NewRestLengthPositions);
	}
	if (XAnisoSpringConstraints)
	{
		XAnisoSpringConstraints->ResetRestLengths(NewRestLengthPositions);
	}
	if (XBendingConstraints)
	{
		XBendingConstraints->ResetRestLengths(NewRestLengthPositions);
	}
	if (BendingConstraints)
	{
		BendingConstraints->ResetRestLengths(NewRestLengthPositions);
	}
	if (BendingElementConstraints)
	{
		BendingElementConstraints->ResetRestLengths(NewRestLengthPositions, ConfigProperties, WeightMaps);
	}
	if (XBendingElementConstraints)
	{
		XBendingElementConstraints->ResetRestLengths(NewRestLengthPositions, ConfigProperties, WeightMaps);
	}
	if (XAnisoBendingElementConstraints)
	{
		XAnisoBendingElementConstraints->ResetRestLengths(NewRestLengthPositions, ConfigProperties, WeightMaps);
	}
	if (XAreaConstraints)
	{
		XAreaConstraints->ResetRestLengths(NewRestLengthPositions);
	}
	if (AreaConstraints)
	{
		AreaConstraints->ResetRestLengths(NewRestLengthPositions);
	}
}
} // namespace Chaos
