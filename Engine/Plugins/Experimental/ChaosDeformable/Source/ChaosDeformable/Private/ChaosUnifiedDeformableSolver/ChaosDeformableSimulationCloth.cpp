// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#endif
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosCloth/ChaosClothingAccessoryMeshData.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosCloth/ChaosClothComplexColliders.h"
#include "ChaosCloth/ChaosClothingPatternData.h"
#include "ChaosDeformable/ChaosDeformablePrivate.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/SoftsExternalForces.h"
#include "Chaos/SoftsSimulationSpace.h"
#include "Chaos/VelocityField.h"
#include "Containers/ArrayView.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "HAL/IConsoleManager.h"
#include "ClothingSimulation.h"

//TODO: clean up include
namespace Chaos
{

namespace DeformableSimulationClothDefault
{
	constexpr int32 MassMode = (int32)FDeformableSimulationCloth::EMassMode::Density;
	constexpr bool bUseGeodesicTethers = true;
	constexpr float MassValue = 0.35f;
	constexpr float MinPerParticleMass = 0.0001f;
	constexpr float CollisionThickness = Softs::FPBDSoftBodyCollisionConstraint::DefaultCollisionThickness;
	constexpr float FrictionCoefficient = Softs::FPBDSoftBodyCollisionConstraint::DefaultFrictionCoefficient;
	constexpr float DampingCoefficient = 0.01f;
	constexpr float LocalDampingCoefficient = 0.0f;
	constexpr float Drag = 0.035f;
	constexpr float Lift = 0.035f;
	constexpr float Pressure = 0.f;
	constexpr float AirDensity = 1.225f;  // Air density in kg/m^3
	constexpr float GravityScale = Softs::FExternalForces::DefaultGravityScale; // 1.f;
	constexpr float GravityZOverride = Softs::FExternalForces::DefaultGravityZOverride; // -980.665f;
}

namespace DeformableSimulationClothPrivate
{
	// Skin the mesh into the solver animation arrays, wrapping the old positions from the previous LOD on LOD changes
	static void UpdateMesh(
		FClothingSimulationMesh& Mesh,
		Softs::FUnifiedDeformableSolver* Solver,
		int32 PrevLODIndex,
		int32 LODIndex,
		int32 PrevParticleRangeId,
		int32 ParticleRangeId,
		int32 ActiveMorphTargetIndex = INDEX_NONE,
		float ActiveMorphTargetWeight = 0.f)
	{
		check(Solver);
		if (!Mesh.IsValidLODIndex(LODIndex) || Mesh.GetNumPoints(LODIndex) == 0)
		{
			return;
		}
		const bool bWrapFromPrevLOD = LODIndex != PrevLODIndex && Mesh.IsValidLODIndex(PrevLODIndex) && Mesh.GetNumPoints(PrevLODIndex) > 0;
		Mesh.Update(
			Solver->GetLocalSpaceScale(),
			Solver->GetLocalSpaceLocation(),
			PrevLODIndex,
			LODIndex,
			Solver->GetAnimationPositionsView(ParticleRangeId),
			Solver->GetAnimationNormalsView(ParticleRangeId),
			Solver->GetOldAnimationPositionsView(ParticleRangeId),
			Solver->GetOldAnimationNormalsView(ParticleRangeId),
			bWrapFromPrevLOD ? TConstArrayView<Softs::FSolverVec3>(Solver->GetOldAnimationPositionsView(PrevParticleRangeId)) : TConstArrayView<Softs::FSolverVec3>(),
			bWrapFromPrevLOD ? TConstArrayView<Softs::FSolverVec3>(Solver->GetOldAnimationNormalsView(PrevParticleRangeId)) : TConstArrayView<Softs::FSolverVec3>(),
			ActiveMorphTargetIndex,
			ActiveMorphTargetWeight);
	}
}

struct FDeformableSimulationCloth::FLODDataCloth
{
	// Input mesh
	const int32 LODIndex;
	const int32 NumParticles;
	const TMap<FString, TConstArrayView<FRealSingle>> WeightMaps;
	const TMap<FString, const TSet<int32>*> VertexSets;
	const TMap<FString, const TSet<int32>*> FaceSets;
	const TMap<FString, TConstArrayView<int32>> FaceIntMaps;
	const TArray<TConstArrayView<TTuple<int32, int32, FRealSingle>>> Tethers;
	const TSharedPtr<const FManagedArrayCollection> ManagedArrayCollection;

	const FClothingPatternData PatternData;
	const FTriangleMesh NoOffsetTriangleMesh;

	// Per Solver data
	struct FSolverData
	{
		int32 ParticleRangeId = INDEX_NONE;

		TMap<FName, FClothingAccessoryMeshData> AccessoryMeshData;
	};
	FSolverData SolverData;

	// Cached property facade data
	int32 ActiveMorphTarget = INDEX_NONE;
	float ActiveMorphTargetWeight = 0.f;

	// Stats (zero-particle LODs never run the counting loop)
	int32 NumKinematicParticles = 0;
	int32 NumDynamicParticles = 0;

	FLODDataCloth(
		const int32 InNumParticles,
		const FClothingSimulationMesh& Mesh,
		const int32 InLODIndex,
		bool bUseGeodesicTethers,
		TMap<FString, TConstArrayView<FRealSingle>>&& InWeightMaps,
		TMap<FString, const TSet<int32>*>&& InVertexSets,
		TMap<FString, const TSet<int32>*>&& InFaceSets,
		TMap<FString, TConstArrayView<int32>>&& InFaceIntMaps,
		const Softs::FCollectionPropertyFacade& ConfigProperties);

	virtual ~FLODDataCloth() = default;

	static int32 GetNumPointsFromMesh(const FClothingSimulationMesh& InMesh, int32 InLODIndex);
	static FTriangleMesh BuildTriangleMesh(const TConstArrayView<uint32>& Indices, const int32 NumParticles);

	void UpdateCachedProperties(const FClothingSimulationMesh& Mesh,
		const int32 InLODIndex, const Softs::FCollectionPropertyFacade& PropertyCollection, bool bForce = false);

	virtual void AddParticles(Softs::FUnifiedDeformableSolver* Solver, ::Chaos::FDeformableSimulationCloth* Cloth);
	virtual void Add(Softs::FUnifiedDeformableSolver* Solver, FDeformableSimulationCloth* Cloth);
	void Remove();

	virtual void Update(Softs::FUnifiedDeformableSolver* Solver, FDeformableSimulationCloth* Cloth);

	void Enable(Softs::FUnifiedDeformableSolver* Solver, bool bEnable) const;

	void UpdateAccessoryMeshes(Softs::FUnifiedDeformableSolver* Solver);
	void ResetAccessoryMeshes(Softs::FUnifiedDeformableSolver* Solver);
	void ResetStartPose(Softs::FUnifiedDeformableSolver* Solver);
	void ApplyPreSimulationTransformsToAccessoryMeshes(Softs::FUnifiedDeformableSolver* Solver, const Softs::FSolverVec3& DeltaLocalSpaceLocation, const Softs::FSolverRigidTransform3& GroupSpaceTransform, const Softs::FSolverReal DeltaTime);
	void PreSubstepAccessoryMeshes(Softs::FUnifiedDeformableSolver* Solver, const Softs::FSolverReal InterpolationAlpha);

	void UpdateNormals(Softs::FUnifiedDeformableSolver* Solver) const;


	// This can update every frame, so should be cached
	UE_CHAOS_DECLARE_PROPERTYCOLLECTION_NAME(ActiveMorphTarget, float);

};

using namespace Softs;
FDeformableSimulationCloth::FLODDataCloth::FLODDataCloth(
	const int32 InNumParticles,
	const FClothingSimulationMesh& InMesh,
	const int32 InLODIndex,
	bool bUseGeodesicTethers,
	TMap<FString, TConstArrayView<FRealSingle>>&& InWeightMaps,
	TMap<FString, const TSet<int32>*>&& InVertexSets,
	TMap<FString, const TSet<int32>*>&& InFaceSets,
	TMap<FString, TConstArrayView<int32>>&& InFaceIntMaps,
	const Softs::FCollectionPropertyFacade& PropertyCollection)
	: LODIndex(InLODIndex)
	, NumParticles(InNumParticles)
	, WeightMaps(MoveTemp(InWeightMaps))
	, VertexSets(MoveTemp(InVertexSets))
	, FaceSets(MoveTemp(InFaceSets))
	, FaceIntMaps(MoveTemp(InFaceIntMaps))
	, Tethers(InMesh.GetTethers(InLODIndex, bUseGeodesicTethers))
	, ManagedArrayCollection(InMesh.GetManagedArrayCollection(InLODIndex))
	, PatternData(NumParticles, InMesh.GetIndices(InLODIndex), InMesh.GetPatternPositions(InLODIndex), InMesh.GetPatternIndices(InLODIndex), InMesh.GetPatternToWeldedIndices(InLODIndex))
	, NoOffsetTriangleMesh(BuildTriangleMesh(InMesh.GetIndices(InLODIndex), NumParticles))
	, ActiveMorphTargetIndex(PropertyCollection)
{
	UpdateCachedProperties(InMesh, InLODIndex, PropertyCollection, true);
}

int32 FDeformableSimulationCloth::FLODDataCloth::GetNumPointsFromMesh(const FClothingSimulationMesh& InMesh, int32 InLODIndex)
{
	return InMesh.GetNumPoints(InLODIndex);
}

FTriangleMesh FDeformableSimulationCloth::FLODDataCloth::BuildTriangleMesh(const TConstArrayView<uint32>& Indices, const int32 InNumParticles)
{
	FTriangleMesh OutTriangleMesh;
	// Build a sim friendly triangle mesh with range local (zero offset) indices
	const int32 NumElements = Indices.Num() / 3;
	TArray<TVec3<int32>> Elements;
	Elements.Reserve(NumElements);

	for (int32 i = 0; i < NumElements; ++i)
	{
		const int32 Index = 3 * i;
		Elements.Add(
			{ static_cast<int32>(Indices[Index]),
			 static_cast<int32>(Indices[Index + 1]),
			 static_cast<int32>(Indices[Index + 2]) });
	}

	OutTriangleMesh.Init(MoveTemp(Elements), 0, InNumParticles - 1);
	OutTriangleMesh.GetPointToTriangleMap(); // Builds map for later use by GetPointNormals(), and the velocity fields
	return OutTriangleMesh;
}

void FDeformableSimulationCloth::FLODDataCloth::UpdateCachedProperties(const FClothingSimulationMesh& InMesh,
	const int32 InLODIndex, const Softs::FCollectionPropertyFacade& InPropertyCollection, bool bForce)
{
	if (ActiveMorphTargetIndex != INDEX_NONE && (bForce || IsActiveMorphTargetMutable(InPropertyCollection)))
	{
		ActiveMorphTargetWeight = FMath::Clamp(GetActiveMorphTarget(InPropertyCollection), -1.f, 1.f);

		if (bForce || IsActiveMorphTargetStringDirty(InPropertyCollection))
		{
			ActiveMorphTarget = InMesh.FindMorphTargetByName(InLODIndex, GetActiveMorphTargetString(InPropertyCollection));
		}
	}
}

void FDeformableSimulationCloth::FLODDataCloth::AddParticles(FUnifiedDeformableSolver* InSolver, FDeformableSimulationCloth* Cloth)
{
	check(InSolver);
	check(Cloth);
	check(Cloth->ClothMesh);

	check(SolverData.ParticleRangeId == INDEX_NONE);
	FSolverData& SolverDatum = SolverData;
	// Add particles
	SolverDatum.ParticleRangeId = InSolver->AddParticles(NumParticles, Cloth->GroupId, EDeformableType::Cloth);
	if (!NumParticles)
	{
		return;
	}

	const TConstArrayView<FName> AccessoryMeshes = Cloth->ClothMesh->GetAllAccessoryMeshNames(LODIndex);
	SolverDatum.AccessoryMeshData.Reserve(AccessoryMeshes.Num());
	for (const FName& AccessoryMeshName : AccessoryMeshes)
	{
		if (const FClothingSimulationAccessoryMesh* const AccessoryMesh = Cloth->ClothMesh->GetAccessoryMesh(LODIndex, AccessoryMeshName))
		{
			FClothingAccessoryMeshData& MeshData = SolverDatum.AccessoryMeshData.Add(AccessoryMeshName, FClothingAccessoryMeshData(NumParticles, *AccessoryMesh));
			MeshData.AllocateParticles();
		}
	}

	const FTriangleMesh& TriangleMesh = NoOffsetTriangleMesh;

	// Update source mesh for this LOD, this is required prior to reset the start pose
	DeformableSimulationClothPrivate::UpdateMesh(*Cloth->ClothMesh, InSolver, INDEX_NONE, LODIndex, 0, SolverDatum.ParticleRangeId);
	UpdateAccessoryMeshes(InSolver);

	// Reset the particles start pose before setting up mass and constraints
	ResetStartPose(InSolver);

	// Initialize the normals, in case the sim data is queried before the simulation steps
	UpdateNormals(InSolver);

	// Retrieve config properties
	check(Cloth->Config);
	const Softs::FCollectionPropertyFacade& ConfigProperties = Cloth->Config->GetProperties(LODIndex);

	// Retrieve MaxDistance information (weight map and Low/High values)
	const Softs::FPBDFlatWeightMapView MaxDistances(
		Softs::FPBDSphericalConstraint::GetWeightedFloatMaxDistance(ConfigProperties, FVector2f(0.f, 1.f)),
		WeightMaps.FindRef(Softs::FPBDSphericalConstraint::GetMaxDistanceString(ConfigProperties, Softs::FPBDSphericalConstraint::MaxDistanceName.ToString())),
		NumParticles);

	const TSet<int32>* const KinematicVertices3DSet = VertexSets.FindRef(FDeformableSimulationCloth::GetKinematicVertices3DString(ConfigProperties, KinematicVertices3DName.ToString()), nullptr);

	// Set the particle masses
	static const FRealSingle KinematicDistanceThreshold = 0.1f;  // TODO: This is not the same value as set in the painting UI but we might want to expose this value as parameter
	auto KinematicPredicate =
		[&MaxDistances, KinematicVertices3DSet](int32 Index)
		{
			return MaxDistances.GetValue(Index) < KinematicDistanceThreshold || (KinematicVertices3DSet && KinematicVertices3DSet->Contains(Index));
		};

	const int32 MassMode = FDeformableSimulationCloth::GetMassMode(ConfigProperties, DeformableSimulationClothDefault::MassMode);

	constexpr FRealSingle MinPerParticleMassClampMin = UE_SMALL_NUMBER;
	const FRealSingle MinPerParticleMass = FMath::Max((FRealSingle)FDeformableSimulationCloth::GetMinPerParticleMass(ConfigProperties, DeformableSimulationClothDefault::MinPerParticleMass), MinPerParticleMassClampMin);

	switch (MassMode)
	{
	default:
		check(false);
	case EMassMode::UniformMass:
	{
		const FVector2f MassValue = FDeformableSimulationCloth::GetWeightedFloatMassValue(ConfigProperties, DeformableSimulationClothDefault::MassValue);
		const TConstArrayView<float> MassValueMultipliers = WeightMaps.FindRef(FDeformableSimulationCloth::GetMassValueString(ConfigProperties, MassValueName.ToString()));
		InSolver->SetParticleMassUniform(SolverDatum.ParticleRangeId, MassValue, MassValueMultipliers, MinPerParticleMass, TriangleMesh, KinematicPredicate);
	}
	break;
	case EMassMode::TotalMass:
	{
		const FRealSingle MassValue = FDeformableSimulationCloth::GetMassValue(ConfigProperties, DeformableSimulationClothDefault::MassValue);
		InSolver->SetParticleMassFromTotalMass(SolverDatum.ParticleRangeId, MassValue, MinPerParticleMass, TriangleMesh, KinematicPredicate);
	}
	break;
	case EMassMode::Density:
	{
		const FVector2f MassValue = FDeformableSimulationCloth::GetWeightedFloatMassValue(ConfigProperties, DeformableSimulationClothDefault::MassValue);
		const TConstArrayView<float> MassValueMultipliers = WeightMaps.FindRef(FDeformableSimulationCloth::GetMassValueString(ConfigProperties, MassValueName.ToString()));
		InSolver->SetParticleMassFromDensity(SolverDatum.ParticleRangeId, MassValue, MassValueMultipliers, MinPerParticleMass, TriangleMesh, KinematicPredicate);
	}
	break;
	}
}

void FDeformableSimulationCloth::FLODDataCloth::Add(FUnifiedDeformableSolver* InSolver, FDeformableSimulationCloth* Cloth)
{
	check(InSolver);
	check(Cloth);
	check(Cloth->ClothMesh);

	FSolverData& SolverDatum = SolverData;
	if (!NumParticles)
	{
		return;
	}

	check(SolverDatum.ParticleRangeId != INDEX_NONE);
	const int32 ParticleRangeId = SolverDatum.ParticleRangeId;

	// Retrieve the component's scale
	const FReal LocalSpaceScale = InSolver->GetLocalSpaceScale();
	check(LocalSpaceScale > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
	const Softs::FSolverReal MeshScale = Cloth->ClothMesh->GetScale() * LocalSpaceScaleInv;

	const FTriangleMesh& TriangleMesh = NoOffsetTriangleMesh;

	// Retrieve config properties
	check(Cloth->Config);
	const Softs::FCollectionPropertyFacade& ConfigProperties = Cloth->Config->GetProperties(LODIndex);

	// Setup solver constraints
	if (FDeformableClothConstraints* ClothConstraints = InSolver->GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(ParticleRangeId))
	{
		const TArray<const FClothComplexColliders*> ComplexColliders(Cloth->GatherComplexColliders());

		// Create constraints
		const bool bEnabled = false;  // Set constraint disabled by default
		ClothConstraints->AddRules(ConfigProperties, InSolver->GetDeformableCollectionProperties(), TriangleMesh, &PatternData, WeightMaps, VertexSets, FaceSets, FaceIntMaps, Tethers, MeshScale, bEnabled, ComplexColliders, ManagedArrayCollection, &SolverDatum.AccessoryMeshData);
	}

	// Update LOD stats
	const TConstArrayView<Softs::FSolverReal> InvMasses = InSolver->GetParticleInvMassesView(ParticleRangeId);
	NumKinematicParticles = 0;
	NumDynamicParticles = 0;
	for (int32 Index = 0; Index < NumParticles; ++Index)
	{
		if (InvMasses[Index] == (Softs::FSolverReal)0.)
		{
			++NumKinematicParticles;
		}
		else
		{
			++NumDynamicParticles;
		}
	}
}

void FDeformableSimulationCloth::FLODDataCloth::Remove()
{
	SolverData = FSolverData{};
}

void FDeformableSimulationCloth::FLODDataCloth::Update(FUnifiedDeformableSolver* InSolver, FDeformableSimulationCloth* Cloth)
{
	check(InSolver);
	check(Cloth);
	const FSolverData& SolverDatum = SolverData;

	// Zero-particle LODs have no particle range
	const int32 ParticleRangeId = SolverDatum.ParticleRangeId;
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	// Update the animatable constraint parameters
	if (FDeformableClothConstraints* ClothConstraints = InSolver->GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(ParticleRangeId))
	{
		check(Cloth->Config);
		const FReal LocalSpaceScale = InSolver->GetLocalSpaceScale();
		check(LocalSpaceScale > UE_SMALL_NUMBER);
		const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
		const Softs::FSolverReal MeshScale = Cloth->ClothMesh->GetScale() * LocalSpaceScaleInv;
		const Softs::FSolverReal MaxDistancesScale = (Softs::FSolverReal)Cloth->MaxDistancesMultiplier;
		ClothConstraints->Update(Cloth->Config->GetProperties(LODIndex), WeightMaps, VertexSets, FaceSets, FaceIntMaps, MeshScale, SolverDatum.AccessoryMeshData, MaxDistancesScale, InSolver->GetLocalSpaceRotation(), Cloth->GetReferenceBoneSpaceRotation());

		if (const TSharedPtr<Softs::FPBDSkinnedTriangleMeshCollisionConstraints>& SkinnedTriangleCollisionConstraint = ClothConstraints->GetSkinnedTriangleCollisionsConstraint())
		{
			const Softs::FSolverReal MinLODSize = SkinnedTriangleCollisionConstraint->GetCollisionThickness() + SkinnedTriangleCollisionConstraint->GetMaxClothCollisionThickness();
			for (FClothComplexColliders* const ComplexCollider : Cloth->GatherComplexColliders())
			{
				ComplexCollider->SetMinLODSize(MinLODSize);
			}
		}
	}
}

void FDeformableSimulationCloth::FLODDataCloth::Enable(FUnifiedDeformableSolver* InSolver, bool bEnable) const
{
	check(InSolver);
	// Zero-particle LODs have no particle range
	const int32 ParticleRangeId = SolverData.ParticleRangeId;
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	// Enable particles (and related constraints)
	InSolver->EnableParticles(ParticleRangeId, bEnable);
}

void FDeformableSimulationCloth::FLODDataCloth::ResetStartPose(FUnifiedDeformableSolver* InSolver)
{
	check(InSolver);
	if (!ensure(SolverData.ParticleRangeId != INDEX_NONE))  // Creation only, after AddParticles assigned the range
	{
		return;
	}
	InSolver->ResetStartPose(SolverData.ParticleRangeId, NumParticles);
	ResetAccessoryMeshes(InSolver);
}

void FDeformableSimulationCloth::FLODDataCloth::UpdateAccessoryMeshes(FUnifiedDeformableSolver* InSolver)
{
	check(InSolver);

	FSolverData& SolverDatum = SolverData;
	for (TPair<FName, FClothingAccessoryMeshData>& AccessoryMesh : SolverDatum.AccessoryMeshData)
	{
		AccessoryMesh.Get<1>().Update(InSolver->GetLocalSpaceScale(), InSolver->GetLocalSpaceLocation());
	}
}

void FDeformableSimulationCloth::FLODDataCloth::ResetAccessoryMeshes(FUnifiedDeformableSolver* InSolver)
{
	check(InSolver);

	FSolverData& SolverDatum = SolverData;
	for (TPair<FName, FClothingAccessoryMeshData>& AccessoryMesh : SolverDatum.AccessoryMeshData)
	{
		AccessoryMesh.Get<1>().ResetStartPose();
	}
}

void FDeformableSimulationCloth::FLODDataCloth::ApplyPreSimulationTransformsToAccessoryMeshes(FUnifiedDeformableSolver* InSolver, const Softs::FSolverVec3& DeltaLocalSpaceLocation, const Softs::FSolverRigidTransform3& GroupSpaceTransform, const Softs::FSolverReal DeltaTime)
{
	check(InSolver);

	FSolverData& SolverDatum = SolverData;
	for (TPair<FName, FClothingAccessoryMeshData>& AccessoryMesh : SolverDatum.AccessoryMeshData)
	{
		AccessoryMesh.Get<1>().ApplyPreSimulationTransforms(DeltaLocalSpaceLocation, GroupSpaceTransform, DeltaTime);
	}
}

void FDeformableSimulationCloth::FLODDataCloth::PreSubstepAccessoryMeshes(FUnifiedDeformableSolver* InSolver, const Softs::FSolverReal InterpolationAlpha)
{
	check(InSolver);

	FSolverData& SolverDatum = SolverData;
	for (TPair<FName, FClothingAccessoryMeshData>& AccessoryMesh : SolverDatum.AccessoryMeshData)
	{
		AccessoryMesh.Get<1>().PreSubstep(InterpolationAlpha);
	}
}

void FDeformableSimulationCloth::FLODDataCloth::UpdateNormals(FUnifiedDeformableSolver* InSolver) const
{
	check(InSolver);

	const FSolverData& SolverDatum = SolverData;
	const int32 ParticleRangeId = SolverDatum.ParticleRangeId;

	if (ParticleRangeId != INDEX_NONE)
	{
		const TConstArrayView<Softs::FSolverVec3> Points = InSolver->GetParticleXsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> Normals = InSolver->GetNormalsView(ParticleRangeId);
		TArray<Softs::FSolverVec3> FaceNormals;
		NoOffsetTriangleMesh.GetFaceNormals(FaceNormals, Points, /*ReturnEmptyOnError =*/ false);
		NoOffsetTriangleMesh.GetPointNormals(Normals, TConstArrayView<Softs::FSolverVec3>(FaceNormals), /*bUseGlobalArray =*/ false);
	}
}

using namespace Softs;
FDeformableSimulationCloth::FDeformableSimulationCloth(
	FDeformableSimulationConfig* InConfig,
	FClothingSimulationMesh* InMesh,
	TArray<FDeformableSimulationCollider*>&& InColliders,
	uint32 InGroupId)
	: FDeformableSimulationBase(InConfig, MoveTemp(InColliders), InGroupId)
{
	SetMesh(InMesh);
}

// The base destructor frees the default config owned through PropertyCollection
FDeformableSimulationCloth::~FDeformableSimulationCloth() = default;

void FDeformableSimulationCloth::SetMesh(FClothingSimulationMesh* InMesh)
{
	Mesh = ClothMesh = InMesh;

	// Reset LODs
	const int32 NumLODs = ClothMesh ? ClothMesh->GetNumLODs() : 0;
	LODData.Reset(NumLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		// Regenerate LOD weight maps lookup map
		const TArray<FName> WeightMapNames = ClothMesh->GetWeightMapNames(LODIndex);
		TMap<FString, TConstArrayView<FRealSingle>> WeightMaps;
		WeightMaps.Reserve(WeightMapNames.Num());

		const TArray<TConstArrayView<FRealSingle>> WeightMapArray = ClothMesh->GetWeightMaps(LODIndex);
		ensure(WeightMapArray.Num() == WeightMapNames.Num());

		for (int32 WeightMapIndex = 0; WeightMapIndex < WeightMapNames.Num(); ++WeightMapIndex)
		{
			WeightMaps.Add(WeightMapNames[WeightMapIndex].ToString(),
				WeightMapArray.IsValidIndex(WeightMapIndex) ?
				WeightMapArray[WeightMapIndex] :
				TConstArrayView<FRealSingle>());
		}

		TMap<FString, const TSet<int32>*> VertexSets = ClothMesh->GetVertexSets(LODIndex);
		TMap<FString, const TSet<int32>*> FaceSets = ClothMesh->GetFaceSets(LODIndex);
		TMap<FString, TConstArrayView<int32>> FaceIntMaps = ClothMesh->GetFaceIntMaps(LODIndex);

		const bool bUseGeodesicTethers = GetUseGeodesicTethers(Config->GetProperties(LODIndex), DeformableSimulationClothDefault::bUseGeodesicTethers);

		// Add LOD data
		LODData.Add(MakeUnique<FLODDataCloth>(
			FLODDataCloth::GetNumPointsFromMesh(*ClothMesh, LODIndex),
			*ClothMesh,
			LODIndex,
			bUseGeodesicTethers,
			MoveTemp(WeightMaps),
			MoveTemp(VertexSets),
			MoveTemp(FaceSets),
			MoveTemp(FaceIntMaps),
			Config->GetProperties(LODIndex)
		));
	}
}

void FDeformableSimulationCloth::AddLODData()
{
	// Add all particles first and in reverse order so that all particle offsets are setup
	// when adding the LOD constraints.
	for (int32 Index = LODData.Num() - 1; Index >= 0; --Index)
	{
		LODData[Index]->AddParticles(Solver, this);
	}
	for (int32 Index = 0; Index < LODData.Num(); ++Index)
	{
		LODData[Index]->Add(Solver, this);
	}
}

void FDeformableSimulationCloth::RemoveLODData()
{
	for (TUniquePtr<FLODDataCloth>& LODDatum : LODData)
	{
		LODDatum->Remove();
	}
}

int32 FDeformableSimulationCloth::GetNumParticles(int32 InLODIndex) const
{
	return LODData.IsValidIndex(InLODIndex) ? LODData[InLODIndex]->NumParticles : 0;
}

int32 FDeformableSimulationCloth::GetParticleRangeId(int32 InLODIndex) const
{
	return LODData.IsValidIndex(InLODIndex) ? LODData[InLODIndex]->SolverData.ParticleRangeId : INDEX_NONE;
}

int32 FDeformableSimulationCloth::GetNumLODData() const
{
	return LODData.Num();
}

const FTriangleMesh& FDeformableSimulationCloth::GetTriangleMesh() const
{
	static const FTriangleMesh EmptyTriangleMesh;

	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->NoOffsetTriangleMesh : EmptyTriangleMesh;
}

const FTriangleMesh* FDeformableSimulationCloth::GetTriangleMesh(int32 InLODIndex) const
{
	return LODData.IsValidIndex(InLODIndex) && LODData[InLODIndex]->NumParticles > 0 ? &LODData[InLODIndex]->NoOffsetTriangleMesh : nullptr;
}

TConstArrayView<FRealSingle> FDeformableSimulationCloth::GetWeightMapByName(const FString& Name) const
{
	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->WeightMaps.FindRef(Name) : TConstArrayView<FRealSingle>();
}

FString FDeformableSimulationCloth::GetPropertyString(const FName& Property) const
{
	check(Config);
	return Config->GetProperties(CurrentLODIndex).GetStringValue(Property);
}

TConstArrayView<FRealSingle> FDeformableSimulationCloth::GetWeightMapByProperty(const FName& Property) const
{
	check(Config);
	const FString PropertyString = Config->GetProperties(CurrentLODIndex).GetStringValue(Property);
	return GetWeightMapByName(PropertyString);
}

TSet<FString> FDeformableSimulationCloth::GetAllWeightMapNames() const
{
	TSet<FString> Names;
	for (const TUniquePtr<FLODDataCloth>& Data : LODData)
	{
		TSet<FString> LODNames;
		Data->WeightMaps.GetKeys(LODNames);
		Names.Append(MoveTemp(LODNames));
	}
	return Names;
}

const TSet<int32>* FDeformableSimulationCloth::GetVertexSetByName(const FString& Name) const
{
	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->VertexSets.FindRef(Name) : nullptr;
}

TSet<FString> FDeformableSimulationCloth::GetAllVertexSetNames() const
{
	TSet<FString> Names;
	for (const TUniquePtr<FLODDataCloth>& Data : LODData)
	{
		TSet<FString> LODNames;
		Data->VertexSets.GetKeys(LODNames);
		Names.Append(MoveTemp(LODNames));
	}
	return Names;
}

TConstArrayView<int32> FDeformableSimulationCloth::GetFaceIntMapByName(const FString& Name) const
{
	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->FaceIntMaps.FindRef(Name) : TConstArrayView<int32>();
}

TConstArrayView<int32> FDeformableSimulationCloth::GetFaceIntMapByProperty(const FName& Property) const
{
	check(Config);
	const FString PropertyString = Config->GetProperties(CurrentLODIndex).GetStringValue(Property);
	return GetFaceIntMapByName(PropertyString);
}

const TArray<TConstArrayView<TTuple<int32, int32, float>>>& FDeformableSimulationCloth::GetTethers() const
{
	static const TArray<TConstArrayView<TTuple<int32, int32, float>>> EmptyTethers;
	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->Tethers : EmptyTethers;
}

int32 FDeformableSimulationCloth::GetCurrentMorphTargetIndex() const
{
	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->ActiveMorphTarget : INDEX_NONE;
}

FRealSingle FDeformableSimulationCloth::GetCurrentMorphTargetWeight() const
{
	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->ActiveMorphTargetWeight : 0.f;
}

TSet<FString> FDeformableSimulationCloth::GetAllMorphTargetNames() const
{
	TSet<FString> Names;
	for (int32 LODIndex = 0; LODIndex < LODData.Num(); ++LODIndex)
	{
		Names.Append(ClothMesh->GetAllMorphTargetNames(LODIndex));
	}
	return Names;
}

TSet<FName> FDeformableSimulationCloth::GetAllAccessoryMeshNames() const
{
	TSet<FName> Names;
	for (int32 LODIndex = 0; LODIndex < LODData.Num(); ++LODIndex)
	{
		Names.Append(ClothMesh->GetAllAccessoryMeshNames(LODIndex));
	}
	return Names;
}

#if CHAOS_DEBUG_DRAW
void FDeformableSimulationCloth::DebugDrawWindVelocity(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const FDeformableClothConstraints* const ClothConstraints = Solver ? Solver->GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(GetParticleRangeId(CurrentLODIndex)) : nullptr;
	if (const Softs::FVelocityAndPressureField* const VelocityField = ClothConstraints ? ClothConstraints->GetVelocityAndPressureField().Get() : nullptr)
	{
		const FVector Origin = GetReferenceSpaceTransform().GetLocation();
		Draw.SetColor(FLinearColor::Blue);
		Draw.DrawLine(Origin, Origin + Params.WindVelocityLengthScale * DeformableDebugDraw::GetWorldVector(Params, VelocityField->GetVelocity()));
	}
}

void FDeformableSimulationCloth::DebugDrawSimMorphTarget(const Chaos::FDebugDrawHandle& Handle, const FString& MorphTargetName, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	if (GetParticleRangeId(CurrentLODIndex) == INDEX_NONE || !ClothMesh)
	{
		return;
	}

	const int32 LODIndex = CurrentLODIndex;
	int32 MorphTargetIndex = ClothMesh->FindMorphTargetByName(LODIndex, MorphTargetName);
	if (MorphTargetIndex == INDEX_NONE)
	{
		MorphTargetIndex = GetCurrentMorphTargetIndex();
	}
	if (MorphTargetIndex == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<FVector3f> PositionDeltas = ClothMesh->GetMorphTargetPositionDeltas(LODIndex, MorphTargetIndex);
	const TConstArrayView<int32> MorphIndices = ClothMesh->GetMorphTargetIndices(LODIndex, MorphTargetIndex);
	const TConstArrayView<FVector3f> OrigPositions = ClothMesh->GetPositions(LODIndex);

	// Apply morph target deltas to a copy of positions
	TArray<FVector3f> MorphedPositions(OrigPositions.GetData(), OrigPositions.Num());
	for (int32 DeltaIndex = 0; DeltaIndex < MorphIndices.Num(); ++DeltaIndex)
	{
		const int32 VertexIndex = MorphIndices[DeltaIndex];
		MorphedPositions[VertexIndex] += PositionDeltas[DeltaIndex];
	}

	// Draw wireframe mesh with morphed positions
	static const FLinearColor MorphTargetColor = FLinearColor(FColor::Turquoise);
	Draw.SetColor(MorphTargetColor);

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
	{
		const TVec3<int32>& Element = Elements[ElementIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, Softs::FSolverVec3(MorphedPositions[Element.X]));
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, Softs::FSolverVec3(MorphedPositions[Element.Y]));
		const FVector Pos2 = DeformableDebugDraw::GetWorldPosition(Params, Softs::FSolverVec3(MorphedPositions[Element.Z]));
		DeformableDebugDraw::DrawWireTriangle(Handle, Pos0, Pos1, Pos2);
	}
}

void FDeformableSimulationCloth::DebugDrawAccessoryMesh(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	if (GetParticleRangeId(CurrentLODIndex) == INDEX_NONE || !AccessoryMeshExists(Params.AccessoryMeshName))
	{
		return;
	}

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	const TConstArrayView<Softs::FSolverVec3> Positions = GetAccessoryMeshPositions(Params.AccessoryMeshName);

	Draw.SetColor(FLinearColor(FColor::Turquoise));
	for (const TVec3<int32>& Element : Elements)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.X]);
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Y]);
		const FVector Pos2 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Z]);
		Draw.DrawLine(Pos0, Pos1);
		Draw.DrawLine(Pos1, Pos2);
		Draw.DrawLine(Pos2, Pos0);
	}
}

void FDeformableSimulationCloth::DebugDrawAccessoryMeshNormals(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	if (GetParticleRangeId(CurrentLODIndex) == INDEX_NONE || !AccessoryMeshExists(Params.AccessoryMeshName))
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> Positions = GetAccessoryMeshPositions(Params.AccessoryMeshName);
	const TConstArrayView<Softs::FSolverVec3> Normals = GetAccessoryMeshNormals(Params.AccessoryMeshName);
	check(Normals.Num() == Positions.Num());

	Draw.SetColor(FLinearColor(FColor::Turquoise));
	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		Draw.DrawLine(Position, Position + DeformableDebugDraw::GetWorldVector(Params, Normals[ParticleIndex]) * Params.AccessoryMeshNormalLength);
	}
}
#endif

void FDeformableSimulationCloth::UpdateAnimationInput(int32 PrevLODIndex)
{
	const int32 LODIndex = CurrentLODIndex;
	check(Config);
	int32 CurrentLODMorphTargetIndex = INDEX_NONE;
	float CurrentLODMorphTargetWeight = 0.f;
	if (LODIndex != INDEX_NONE)
	{
		const Softs::FCollectionPropertyFacade& ConfigProperties = Config->GetProperties(LODIndex);
		LODData[LODIndex]->UpdateCachedProperties(*ClothMesh, LODIndex, ConfigProperties);
		CurrentLODMorphTargetIndex = LODData[LODIndex]->ActiveMorphTarget;
		CurrentLODMorphTargetWeight = LODData[LODIndex]->ActiveMorphTargetWeight;
		LODData[LODIndex]->UpdateAccessoryMeshes(Solver);
	}

	// Update the source mesh skinned positions
	DeformableSimulationClothPrivate::UpdateMesh(*ClothMesh, Solver, PrevLODIndex, LODIndex, GetParticleRangeId(PrevLODIndex), GetParticleRangeId(LODIndex), CurrentLODMorphTargetIndex, CurrentLODMorphTargetWeight);
}

void FDeformableSimulationCloth::UpdateLOD(int32 PrevLODIndex)
{
	const int32 LODIndex = CurrentLODIndex;
	const int32 PrevParticleRangeId = GetParticleRangeId(PrevLODIndex);
	const int32 ParticleRangeId = GetParticleRangeId(LODIndex);
	if (LODIndex != PrevLODIndex)
	{
		if (PrevLODIndex != INDEX_NONE)
		{
			// Disable previous LOD's particles
			LODData[PrevLODIndex]->Enable(Solver, false);
		}
		if (LODIndex != INDEX_NONE)
		{
			// Enable new LOD's particles
			LODData[LODIndex]->Enable(Solver, true);
			NumActiveKinematicParticles = LODData[LODIndex]->NumKinematicParticles;
			NumActiveDynamicParticles = LODData[LODIndex]->NumDynamicParticles;

			// Wrap new LOD based on previous LOD if possible (can only do 1 level LOD at a time, and both LODs must have particles)
			bNeedsReset = bNeedsReset ||
				ParticleRangeId == INDEX_NONE ||
				PrevParticleRangeId == INDEX_NONE ||
				!ClothMesh->WrapDeformLOD(
					PrevLODIndex,
					LODIndex,
					Solver->GetNormalsView(PrevParticleRangeId).GetData(),
					Solver->GetParticlePandInvMsView(PrevParticleRangeId).GetData(),
					Solver->GetParticleVsView(PrevParticleRangeId).GetData(),
					Solver->GetParticlePandInvMsView(ParticleRangeId).GetData(),
					Solver->GetParticleXsView(ParticleRangeId).GetData(),
					Solver->GetParticleVsView(ParticleRangeId).GetData());

			if (!bNeedsReset)
			{
				LODData[LODIndex]->ResetAccessoryMeshes(Solver);
			}
		}
		else
		{
			NumActiveKinematicParticles = 0;
			NumActiveDynamicParticles = 0;
		}
	}

	if (bNeedsReset && LODIndex != INDEX_NONE)
	{
		LODData[LODIndex]->ResetAccessoryMeshes(Solver);  // After the LOD switch, which can raise the reset; the particles' start pose is reset by the base
	}
}

void FDeformableSimulationCloth::UpdateConstraints(const Softs::FCollectionPropertyFacade& ConfigProperties)
{
	Solver->SetProperties(GetParticleRangeId(CurrentLODIndex), ConfigProperties, LODData[CurrentLODIndex]->WeightMaps, GetDefaultDampingCoefficient());
	LODData[CurrentLODIndex]->Update(Solver, this);

	if (bResetRestLengthsFromMorphTarget)
	{
		bResetRestLengthsFromMorphTarget = false;
		for (int32 Index = 0; Index < LODData.Num(); ++Index)
		{
			FDeformableClothConstraints* const ClothConstraints = Solver->GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(GetParticleRangeId(Index));
			if (!ClothConstraints)
			{
				continue;
			}
			TArray<Softs::FSolverVec3> RestLengthPositions(ClothMesh->GetPositions(Index));
			TArray<Softs::FSolverVec3> RestLengthNormals(ClothMesh->GetNormals(Index));
			const int32 MorphTargetIndex = ClothMesh->FindMorphTargetByName(Index, ResetRestLengthsMorphTargetName);
			if (MorphTargetIndex != INDEX_NONE)
			{
				ClothMesh->ApplyMorphTarget(Index, MorphTargetIndex, 1.f, RestLengthPositions, RestLengthNormals);
			}
			ClothConstraints->ResetRestLengths(RestLengthPositions, Config->GetProperties(Index), LODData[Index]->WeightMaps);
		}
	}
}

void FDeformableSimulationCloth::UpdateNormals()
{
	LODData[CurrentLODIndex]->UpdateNormals(Solver);
}

void FDeformableSimulationCloth::ApplyPreSimulationTransforms(const Softs::FSolverVec3& DeltaLocalSpaceLocation, const Softs::FSolverRigidTransform3& GroupSpaceTransform, const Softs::FSolverReal DeltaTime)
{
	if (CurrentLODIndex != INDEX_NONE)
	{
		LODData[CurrentLODIndex]->ApplyPreSimulationTransformsToAccessoryMeshes(Solver, DeltaLocalSpaceLocation, GroupSpaceTransform, DeltaTime);
	}
}

void FDeformableSimulationCloth::PreSubstep(const Softs::FSolverReal InterpolationAlpha)
{
	if (CurrentLODIndex != INDEX_NONE)
	{
		LODData[CurrentLODIndex]->PreSubstepAccessoryMeshes(Solver, InterpolationAlpha);
	}
}

bool FDeformableSimulationCloth::AccessoryMeshExists(const FName& AccessoryMeshName) const
{
	if (LODData.IsValidIndex(CurrentLODIndex))
	{
		const FLODDataCloth::FSolverData& SolverDatum = LODData[CurrentLODIndex]->SolverData;
		return SolverDatum.AccessoryMeshData.Find(AccessoryMeshName) != nullptr;
	}
	return false;
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationCloth::GetAccessoryMeshPositions(const FName& AccessoryMeshName) const
{
	if (LODData.IsValidIndex(CurrentLODIndex))
	{
		const FLODDataCloth::FSolverData& SolverDatum = LODData[CurrentLODIndex]->SolverData;
		if (const FClothingAccessoryMeshData* const AccessoryMesh = SolverDatum.AccessoryMeshData.Find(AccessoryMeshName))
		{
			return TConstArrayView<Softs::FSolverVec3>(AccessoryMesh->GetAnimationPositions());
		}
	}
	return TConstArrayView<Softs::FSolverVec3>();
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationCloth::GetOldAccessoryMeshPositions(const FName& AccessoryMeshName) const
{
	if (LODData.IsValidIndex(CurrentLODIndex))
	{
		const FLODDataCloth::FSolverData& SolverDatum = LODData[CurrentLODIndex]->SolverData;
		if (const FClothingAccessoryMeshData* const AccessoryMesh = SolverDatum.AccessoryMeshData.Find(AccessoryMeshName))
		{
			return TConstArrayView<Softs::FSolverVec3>(AccessoryMesh->GetOldAnimationPositions());
		}
	}
	return TConstArrayView<Softs::FSolverVec3>();
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationCloth::GetAccessoryMeshNormals(const FName& AccessoryMeshName) const
{
	if (LODData.IsValidIndex(CurrentLODIndex))
	{
		const FLODDataCloth::FSolverData& SolverDatum = LODData[CurrentLODIndex]->SolverData;
		if (const FClothingAccessoryMeshData* const AccessoryMesh = SolverDatum.AccessoryMeshData.Find(AccessoryMeshName))
		{
			return TConstArrayView<Softs::FSolverVec3>(AccessoryMesh->GetAnimationNormals());
		}
	}
	return TConstArrayView<Softs::FSolverVec3>();
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationCloth::GetAccessoryMeshVelocities(const FName& AccessoryMeshName) const
{
	if (LODData.IsValidIndex(CurrentLODIndex))
	{
		const FLODDataCloth::FSolverData& SolverDatum = LODData[CurrentLODIndex]->SolverData;
		if (const FClothingAccessoryMeshData* const AccessoryMesh = SolverDatum.AccessoryMeshData.Find(AccessoryMeshName))
		{
			return TConstArrayView<Softs::FSolverVec3>(AccessoryMesh->GetAnimationVelocities());
		}
	}
	return TConstArrayView<Softs::FSolverVec3>();
}

}  // End namespace Chaos
