// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosCloth/ChaosClothingSolverUtils.h"
#include "ChaosCloth/ChaosSimulationMeshBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ClothVertBoneData.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"

namespace Chaos
{

using namespace Softs;
struct FDeformableSimulationFlesh::FLODDataFlesh
{
	// Input mesh
	const int32 LODIndex;
	const TSharedPtr<const FManagedArrayCollection> ManagedArrayCollection;
	const int32 NumParticles;
	const TMap<FString, TConstArrayView<FRealSingle>> WeightMaps;
	const FTriangleMesh NoOffsetTriangleMesh;

	// Kinematic vertex skinning inputs, built once from the collection bone weights in the shared cloth skinning format
	TArray<int32> SkinnedKinematicIndices;
	TArray<FVector3f> SkinnedKinematicRestPositions;
	TArray<FVector3f> SkinnedKinematicRestNormals;  // The skinning kernel always transforms normals, flesh does not use them
	TArray<FClothVertBoneData> SkinnedKinematicBoneData;
	TArray<int32> UnskinnedKinematicIndices;  // Kinematic vertices without a valid bone influence follow the component
	TArray<Softs::FSolverVec3> SkinnedPositions;
	TArray<Softs::FSolverVec3> SkinnedNormals;

	// Optional per particle skinning skip mask (non zero to skip), for particles driven by transient constraints. Empty skins all kinematic particles.
	TArray<uint8> SkinningSkipMask;

	// Per Solver data
	struct FSolverData
	{
		int32 ParticleRangeId = INDEX_NONE;
	};
	FSolverData SolverData;

	// Stats
	int32 NumKinematicParticles = 0;
	int32 NumDynamicParticles = 0;

	FLODDataFlesh(const FSimulationMeshBase& Mesh, const int32 InLODIndex, TMap<FString, TConstArrayView<FRealSingle>>&& InWeightMaps);

	static int32 GetNumPointsFromCollection(const TSharedPtr<const FManagedArrayCollection> Collection);
	static FTriangleMesh BuildTriangleMesh(const TSharedPtr<const FManagedArrayCollection> InManagedArrayCollection, const int32 InNumParticles);
	void BuildSkinningData(TConstArrayView<int32> BoneMap);
	void SkinKinematicParticles(FUnifiedDeformableSolver* Solver, const FTransform3f& ComponentToLocalSpace, TConstArrayView<int32> BoneMap, const TArray<FMatrix44f>& RefToLocalMatrices);

	void AddParticles(FUnifiedDeformableSolver* Solver, ::Chaos::FDeformableSimulationFlesh* Flesh);
	void UpdateAnimationPositions(FUnifiedDeformableSolver* Solver, const FTransform3f& ComponentToLocalSpace, TConstArrayView<int32> BoneMap, const TArray<FMatrix44f>& RefToLocalMatrices, bool bStartPose);
	void Add(FUnifiedDeformableSolver* Solver, FDeformableSimulationFlesh* Flesh);
	void Update(FUnifiedDeformableSolver* Solver, FDeformableSimulationFlesh* Flesh);
	void Remove();
	void UpdateNormals(FUnifiedDeformableSolver* Solver) const;
};

FDeformableSimulationFlesh::FLODDataFlesh::FLODDataFlesh(
	const FSimulationMeshBase& InMesh,
	const int32 InLODIndex,
	TMap<FString, TConstArrayView<FRealSingle>>&& InWeightMaps)
	: LODIndex(InLODIndex)
	, ManagedArrayCollection(InMesh.GetManagedArrayCollection(InLODIndex))
	, NumParticles(GetNumPointsFromCollection(ManagedArrayCollection))
	, WeightMaps(MoveTemp(InWeightMaps))
	, NoOffsetTriangleMesh(BuildTriangleMesh(ManagedArrayCollection, NumParticles))
{
	BuildSkinningData(InMesh.GetBoneMap());
}

void FDeformableSimulationFlesh::FLODDataFlesh::BuildSkinningData(TConstArrayView<int32> BoneMap)
{
	if (!ManagedArrayCollection.IsValid())
	{
		return;
	}
	const TManagedArray<FVector3f>* const Vertex = ManagedArrayCollection->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	const GeometryCollection::Facades::FVertexBoneWeightsFacade WeightsFacade(*ManagedArrayCollection);
	if (!Vertex)
	{
		return;
	}
	if (!WeightsFacade.HasValidBoneIndicesAndWeights())
	{
		// Without bone weights the kinematic vertices follow the component
		for (int32 Index = 0; Index < NumParticles; ++Index)
		{
			if (WeightsFacade.IsKinematicVertex(Index))
			{
				UnskinnedKinematicIndices.Add(Index);
			}
		}
		return;
	}

	const TManagedArray<TArray<int32>>& BoneIndices = WeightsFacade.GetBoneIndices();
	const TManagedArray<TArray<float>>& BoneWeights = WeightsFacade.GetBoneWeights();
	TArray<TPair<float, int32>> Influences;
	for (int32 Index = 0; Index < NumParticles; ++Index)
	{
		if (!WeightsFacade.IsKinematicVertex(Index))
		{
			continue;
		}

		// Keep the influences with a valid bone map entry, strongest first, capped to the skinning format maximum
		Influences.Reset();
		for (int32 InfluenceIndex = 0; InfluenceIndex < BoneIndices[Index].Num(); ++InfluenceIndex)
		{
			const int32 BoneIndex = BoneIndices[Index][InfluenceIndex];
			if (BoneMap.IsValidIndex(BoneIndex) && BoneWeights[Index].IsValidIndex(InfluenceIndex))
			{
				Influences.Emplace(BoneWeights[Index][InfluenceIndex], BoneIndex);
			}
		}
		if (Influences.IsEmpty())
		{
			UnskinnedKinematicIndices.Add(Index);
			continue;
		}
		Influences.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Key > B.Key; });

		FClothVertBoneData& BoneData = SkinnedKinematicBoneData.AddDefaulted_GetRef();
		BoneData.NumInfluences = FMath::Min(Influences.Num(), (int32)FClothVertBoneData::MaxTotalInfluences);

		// Clipped influences rescale the kept weights to the original total weight
		float WeightScale = 1.f;
		if (Influences.Num() > BoneData.NumInfluences)
		{
			float TotalWeight = 0.f;
			float KeptWeight = 0.f;
			for (int32 InfluenceIndex = 0; InfluenceIndex < Influences.Num(); ++InfluenceIndex)
			{
				TotalWeight += Influences[InfluenceIndex].Key;
				KeptWeight += InfluenceIndex < BoneData.NumInfluences ? Influences[InfluenceIndex].Key : 0.f;
			}
			WeightScale = KeptWeight > UE_SMALL_NUMBER ? TotalWeight / KeptWeight : 1.f;
		}
		for (int32 InfluenceIndex = 0; InfluenceIndex < BoneData.NumInfluences; ++InfluenceIndex)
		{
			BoneData.BoneWeights[InfluenceIndex] = Influences[InfluenceIndex].Key * WeightScale;
			BoneData.BoneIndices[InfluenceIndex] = (uint16)Influences[InfluenceIndex].Value;
		}
		SkinnedKinematicIndices.Add(Index);
		SkinnedKinematicRestPositions.Add((*Vertex)[Index]);
	}
	SkinnedKinematicRestNormals.Init(FVector3f::ZAxisVector, SkinnedKinematicIndices.Num());
	SkinnedPositions.SetNumUninitialized(SkinnedKinematicIndices.Num());
	SkinnedNormals.SetNumUninitialized(SkinnedKinematicIndices.Num());
}

void FDeformableSimulationFlesh::FLODDataFlesh::SkinKinematicParticles(FUnifiedDeformableSolver* InSolver, const FTransform3f& ComponentToLocalSpace, TConstArrayView<int32> BoneMap, const TArray<FMatrix44f>& RefToLocalMatrices)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FDeformableSimulationFlesh_SkinKinematicParticles);
	TArrayView<FSolverVec3> AnimationPositions = InSolver->GetAnimationPositionsView(SolverData.ParticleRangeId);
	const bool bUseSkipMask = SkinningSkipMask.Num() == NumParticles;

	if (!SkinnedKinematicIndices.IsEmpty())
	{
		ClothingSolverUtils::SkinPhysicsMesh(
			SkinnedPositions,
			SkinnedNormals,
			SkinnedKinematicRestPositions,
			SkinnedKinematicRestNormals,
			SkinnedKinematicBoneData,
			BoneMap,
			RefToLocalMatrices,
			ComponentToLocalSpace,
			TEXT("Flesh"));

		for (int32 SkinnedIndex = 0; SkinnedIndex < SkinnedKinematicIndices.Num(); ++SkinnedIndex)
		{
			const int32 Index = SkinnedKinematicIndices[SkinnedIndex];
			if (!bUseSkipMask || !SkinningSkipMask[Index])
			{
				AnimationPositions[Index] = SkinnedPositions[SkinnedIndex];
			}
		}
	}

	if (!UnskinnedKinematicIndices.IsEmpty())
	{
		const TManagedArray<FVector3f>& Vertex = ManagedArrayCollection->GetAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
		for (const int32 Index : UnskinnedKinematicIndices)
		{
			if (!bUseSkipMask || !SkinningSkipMask[Index])
			{
				AnimationPositions[Index] = FSolverVec3(ComponentToLocalSpace.TransformPosition(Vertex[Index]));
			}
		}
	}
}

int32 FDeformableSimulationFlesh::FLODDataFlesh::GetNumPointsFromCollection(const TSharedPtr<const FManagedArrayCollection> Collection)
{
	return Collection.IsValid() && Collection->HasAttribute("Vertex", FGeometryCollection::VerticesGroup)? Collection->NumElements(FGeometryCollection::VerticesGroup) : 0;
}

FTriangleMesh FDeformableSimulationFlesh::FLODDataFlesh::BuildTriangleMesh(const TSharedPtr<const FManagedArrayCollection> InManagedArrayCollection, const int32 InNumParticles)
{
	FTriangleMesh OutTriangleMesh;
	
	if (InManagedArrayCollection.IsValid())
	{
		if (const TManagedArray<FIntVector>* Indices = InManagedArrayCollection->FindAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup))
		{
			const int32 NumElements = Indices->Num();
			TArray<TVec3<int32>> Elements;
			Elements.Reserve(NumElements);

			for (int32 i = 0; i < NumElements; ++i)
			{
				Elements.Add(
					{(*Indices)[i][0],
					 (*Indices)[i][1],
					 (*Indices)[i][2] });
			}

			OutTriangleMesh.Init(MoveTemp(Elements), 0, InNumParticles - 1);
			OutTriangleMesh.GetPointToTriangleMap(); // Builds map for later use by GetPointNormals(), and the velocity fields
		}
	}
	return OutTriangleMesh;
}

void FDeformableSimulationFlesh::FLODDataFlesh::AddParticles(FUnifiedDeformableSolver* InSolver, FDeformableSimulationFlesh* Flesh)
{
	check(InSolver);
	check(Flesh);
	check(Flesh->GetMesh());

	check(SolverData.ParticleRangeId == INDEX_NONE);
	FSolverData& SolverDatum = SolverData;
	// Add particles
	SolverDatum.ParticleRangeId = InSolver->AddParticles(NumParticles, Flesh->GetGroupId(), EDeformableType::Flesh);
	if (!NumParticles)
	{
		return;
	}

	const TManagedArray<FVector3f>* Vertex = ManagedArrayCollection->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	const TManagedArray<FSolverReal>* MassArray = ManagedArrayCollection->FindAttribute<FSolverReal>("Mass", FGeometryCollection::VerticesGroup);
	FSolverReal Mass = 100.0;// @todo(chaos) : make user attributes
	GeometryCollection::Facades::FVertexBoneWeightsFacade VertexBoneWeightsFacade(ManagedArrayCollection.ToSharedRef().Get());

	if (Vertex && MassArray)
	{
		auto ChaosM = [](FSolverReal M, const TManagedArray<float>* AM, int32 Index, int32 Num) { return FSolverReal((AM != nullptr) ? (*AM)[Index] : M / FSolverReal(Num)); };
		auto ChaosInvM = [](FSolverReal M) { return FSolverReal(FMath::IsNearlyZero(M) ? 0.0 : 1 / M); };

		FUnifiedDeformableSolver::FPhysicsThreadAccess PhysicsThreadSolver = FUnifiedDeformableSolver::FPhysicsThreadAccess(InSolver, ::Chaos::Softs::FPhysicsThreadAccessor());
		FSolverParticlesRange Particles = PhysicsThreadSolver.GetEvolution()->GetSoftBodyParticlesRange(SolverDatum.ParticleRangeId);
		const FTransform3f ComponentToLocalSpace = Flesh->ComputeComponentToLocalSpace();
		// The particles start at the rest pose, since Add builds the constraints rest shape from them before placing the start pose
		for (int32 vdx = 0; vdx < NumParticles; ++vdx)
		{
			Particles.SetX(vdx, ComponentToLocalSpace.TransformPosition((*Vertex)[vdx]));
			Particles.SetP(vdx, Particles.GetX(vdx));
			Particles.V(vdx) = FSolverVec3(0.f);
			Particles.M(vdx) = VertexBoneWeightsFacade.IsKinematicVertex(vdx) ? 0.f: ChaosM(Mass, MassArray, vdx, NumParticles);
			Particles.InvM(vdx) = ChaosInvM(Particles.M(vdx));
			Particles.PAndInvM(vdx).InvM = Particles.InvM(vdx);
			Particles.Acceleration(vdx) = FSolverVec3(0.f);
		}
	}
}

void FDeformableSimulationFlesh::FLODDataFlesh::UpdateAnimationPositions(FUnifiedDeformableSolver* InSolver, const FTransform3f& ComponentToLocalSpace, TConstArrayView<int32> BoneMap, const TArray<FMatrix44f>& RefToLocalMatrices, bool bStartPose)
{
	if (SolverData.ParticleRangeId == INDEX_NONE || !ManagedArrayCollection.IsValid())
	{
		return;
	}

	// The kinematic particles follow the skinned animation
	SkinKinematicParticles(InSolver, ComponentToLocalSpace, BoneMap, RefToLocalMatrices);

	// The dynamic particles have no animation, so a start pose places them at the rest pose in the current component orientation
	const TManagedArray<FVector3f>* const Vertex = ManagedArrayCollection->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	if (bStartPose && Vertex)
	{
		const GeometryCollection::Facades::FVertexBoneWeightsFacade WeightsFacade(*ManagedArrayCollection);
		TArrayView<FSolverVec3> AnimationPositions = InSolver->GetAnimationPositionsView(SolverData.ParticleRangeId);
		for (int32 vdx = 0; vdx < NumParticles; ++vdx)
		{
			if (!WeightsFacade.IsKinematicVertex(vdx))  // Same test as the skinning above, so zero mass dynamic vertices also get their rest pose
			{
				AnimationPositions[vdx] = ComponentToLocalSpace.TransformPosition((*Vertex)[vdx]);
			}
		}
	}
}

void FDeformableSimulationFlesh::FLODDataFlesh::Add(FUnifiedDeformableSolver* InSolver, FDeformableSimulationFlesh* Flesh)
{
	check(InSolver);
	check(Flesh);
	check(Flesh->GetMesh());

	FSolverData& SolverDatum = SolverData;
	if (!NumParticles)
	{
		return;
	}

	check(SolverDatum.ParticleRangeId != INDEX_NONE);
	const int32 ParticleRangeId = SolverDatum.ParticleRangeId;

	//// Retrieve the component's scale
	const FReal LocalSpaceScale = InSolver->GetLocalSpaceScale();
	check(LocalSpaceScale > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
	const Softs::FSolverReal MeshScale = Flesh->GetMesh()->GetScale() * LocalSpaceScaleInv;

	// Retrieve config properties
	check(Flesh->GetConfig());
	const Softs::FCollectionPropertyFacade& ConfigProperties = Flesh->GetConfig()->GetProperties(LODIndex);

	// Setup solver constraints
	if (FDeformableFleshConstraints* FleshConstraints = InSolver->GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(ParticleRangeId))
	{
		const TArray<const FClothComplexColliders*> ComplexColliders(Flesh->GatherComplexColliders());

		// Create constraints
		FleshConstraints->AddRules(ConfigProperties, InSolver->GetDeformableCollectionProperties(), WeightMaps, MeshScale, ComplexColliders, ManagedArrayCollection);
	}

	// Same placement as a reset, now that the constraints have their rest shape: the start pose animation positions, then the particles at rest on them
	if (ManagedArrayCollection->HasAttribute("Vertex", FGeometryCollection::VerticesGroup) && ManagedArrayCollection->HasAttribute("Mass", FGeometryCollection::VerticesGroup))
	{
		constexpr bool bStartPose = true;
		UpdateAnimationPositions(InSolver, Flesh->ComputeComponentToLocalSpace(), Flesh->GetMesh()->GetBoneMap(), Flesh->GetMesh()->GetRefToLocalMatrices(), bStartPose);
		InSolver->ResetStartPose(ParticleRangeId, NumParticles);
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

void FDeformableSimulationFlesh::FLODDataFlesh::Update(FUnifiedDeformableSolver* InSolver, FDeformableSimulationFlesh* Flesh)
{
	check(InSolver);
	check(Flesh);
	const FSolverData& SolverDatum = SolverData;

	const int32 ParticleRangeId = SolverDatum.ParticleRangeId;
	check(ParticleRangeId != INDEX_NONE);

	check(Flesh->GetConfig());
	const FReal LocalSpaceScale = InSolver->GetLocalSpaceScale();
	check(LocalSpaceScale > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
	const Softs::FSolverReal MeshScale = Flesh->GetMesh()->GetScale() * LocalSpaceScaleInv;

	// Propagate animatable constraint parameters (gravity, wind, damping, etc.) into FExternalForces for this soft body.
	if (FDeformableFleshConstraints* FleshConstraints = InSolver->GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(ParticleRangeId))
	{
		static const TMap<FString, const TSet<int32>*> EmptyVertexSets;
		static const TMap<FString, const TSet<int32>*> EmptyFaceSets;
		static const TMap<FString, TConstArrayView<int32>> EmptyFaceIntMaps;
		FleshConstraints->Update(Flesh->GetConfig()->GetProperties(LODIndex), WeightMaps, EmptyVertexSets, EmptyFaceSets, EmptyFaceIntMaps, MeshScale, (Softs::FSolverReal)1.f, InSolver->GetLocalSpaceRotation(), Flesh->GetReferenceBoneSpaceRotation());
	}
}

void FDeformableSimulationFlesh::FLODDataFlesh::UpdateNormals(FUnifiedDeformableSolver* InSolver) const
{
	check(InSolver);

	const FSolverData& SolverDatum = SolverData;
	const int32 ParticleRangeId = SolverDatum.ParticleRangeId;

	if (ParticleRangeId != INDEX_NONE)
	{
		TConstArrayView<Softs::FSolverVec3> Points = InSolver->GetParticleXsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> Normals = InSolver->GetNormalsView(ParticleRangeId);
		TArray<Softs::FSolverVec3> FaceNormals;
		NoOffsetTriangleMesh.GetFaceNormals(FaceNormals, Points, /*ReturnEmptyOnError =*/ false);
		NoOffsetTriangleMesh.GetPointNormals(Normals, TConstArrayView<Softs::FSolverVec3>(FaceNormals), /*bUseGlobalArray =*/ false);
	}
}

void FDeformableSimulationFlesh::FLODDataFlesh::Remove()
{
	SolverData = FSolverData{};
}

FDeformableSimulationFlesh::FDeformableSimulationFlesh(
	FDeformableSimulationConfig* InConfig,
	FSimulationMeshBase* InMesh,
	TArray<FDeformableSimulationCollider*>&& InColliders,
	uint32 InGroupId)
	: FDeformableSimulationBase(InConfig, MoveTemp(InColliders), InGroupId)
{
	SetMesh(InMesh);
}

FDeformableSimulationFlesh::~FDeformableSimulationFlesh() = default;

void FDeformableSimulationFlesh::SetMesh(FSimulationMeshBase* InMesh)
{
	Mesh = InMesh;

	// Reset LODs
	const int32 NumLODs = Mesh ? Mesh->GetNumLODs() : 0;
	// Flesh has no LOD switching: every LOD's particles stay active, so a multi-LOD flesh would double-simulate
	ensureMsgf(NumLODs <= 1, TEXT("Flesh meshes are expected to have a single simulation LOD (got %d)"), NumLODs);
	LODData.Reset(NumLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
	// Regenerate LOD weight maps lookup map
	const TArray<FName> WeightMapNames = Mesh->GetWeightMapNames(LODIndex);
	TMap<FString, TConstArrayView<FRealSingle>> WeightMaps;
	WeightMaps.Reserve(WeightMapNames.Num());

	const TArray<TConstArrayView<FRealSingle>> WeightMapArray = Mesh->GetWeightMaps(LODIndex);
	ensure(WeightMapArray.Num() == WeightMapNames.Num());

	for (int32 WeightMapIndex = 0; WeightMapIndex < WeightMapNames.Num(); ++WeightMapIndex)
	{
		WeightMaps.Add(WeightMapNames[WeightMapIndex].ToString(),
			WeightMapArray.IsValidIndex(WeightMapIndex) ?
				WeightMapArray[WeightMapIndex] :
				TConstArrayView<FRealSingle>());
	}

		// Add LOD data
		LODData.Add(MakeUnique<FLODDataFlesh>(*Mesh, LODIndex, MoveTemp(WeightMaps)));
	}
}

int32 FDeformableSimulationFlesh::GetNumLODData() const
{
	return LODData.Num();
}

void FDeformableSimulationFlesh::AddLODData()
{
	// Add all particles first so that all particle ranges are set up when adding the LOD constraints.
	for (int32 Index = LODData.Num() - 1; Index >= 0; --Index)
	{
		LODData[Index]->AddParticles(Solver, this);
	}
	// Now add the LOD constraints.
	for (int32 Index = 0; Index < LODData.Num(); ++Index)
	{
		LODData[Index]->Add(Solver, this);
	}
}

void FDeformableSimulationFlesh::RemoveLODData()
{
	for (TUniquePtr<FLODDataFlesh>& LODDatum : LODData)
	{
		LODDatum->Remove();
	}
}

FTransform3f FDeformableSimulationFlesh::ComputeComponentToLocalSpace() const
{
	FTransform ComponentToLocalSpaceReal = Mesh->GetComponentToWorldTransform();
	ComponentToLocalSpaceReal.AddToTranslation(-Solver->GetLocalSpaceLocation());
	check(Solver->GetLocalSpaceScale() > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / Solver->GetLocalSpaceScale();
	ComponentToLocalSpaceReal.MultiplyScale3D(FVec3(LocalSpaceScaleInv));
	ComponentToLocalSpaceReal.ScaleTranslation(LocalSpaceScaleInv);
	return FTransform3f(ComponentToLocalSpaceReal);
}

void FDeformableSimulationFlesh::PreSimulate()
{
	check(Solver);
	if (!Mesh)
	{
		return;
	}

	// Inverse muscle activation: once per advancing frame, from the freshly-posed kinematics (Update skinned the kinematic particles this frame).
	// Only invoked on advancing frames (the solver gates this), so the animated bone transforms / joint pivots are valid.
	const int32 ParticleRangeId = GetParticleRangeId(CurrentLODIndex);
	if (CurrentLODIndex != INDEX_NONE && ParticleRangeId != INDEX_NONE)
	{
		if (FDeformableFleshConstraints* const FleshConstraints = Solver->GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(ParticleRangeId))
		{
			FleshConstraints->SolveInverseMuscleActivation(Solver, Mesh->GetBoneTransforms(), Mesh->GetBoneMap(), ComputeComponentToLocalSpace());
		}
	}
}

void FDeformableSimulationFlesh::UpdateAnimationInput(int32 /*PrevLODIndex*/)
{
	const int32 ParticleRangeId = GetParticleRangeId(CurrentLODIndex);
	if (CurrentLODIndex != INDEX_NONE && ParticleRangeId != INDEX_NONE)
	{
		// A pending reset needs the start pose of all particles, which UpdateReferenceVelocity then rests the particles on
		const bool bStartPose = bNeedsReset;
		LODData[CurrentLODIndex]->UpdateAnimationPositions(Solver, ComputeComponentToLocalSpace(), Mesh->GetBoneMap(), Mesh->GetRefToLocalMatrices(), bStartPose);
	}
}

void FDeformableSimulationFlesh::UpdateLOD(int32 PrevLODIndex)
{
	// Flesh has a single simulation LOD (GetLODIndex clamps to it), so same-LOD constraint sets can only bind flesh at LOD 0
	// TODO: support real flesh LOD switching once multiple flesh assets can serve as distinct LODs
	if (CurrentLODIndex != PrevLODIndex)
	{
		if (CurrentLODIndex != INDEX_NONE)
		{
			NumActiveKinematicParticles = LODData[CurrentLODIndex]->NumKinematicParticles;
			NumActiveDynamicParticles = LODData[CurrentLODIndex]->NumDynamicParticles;
		}
		else
		{
			NumActiveKinematicParticles = 0;
			NumActiveDynamicParticles = 0;
		}
	}
}

void FDeformableSimulationFlesh::UpdateConstraints(const Softs::FCollectionPropertyFacade& ConfigProperties)
{
	Solver->SetProperties(GetParticleRangeId(CurrentLODIndex), ConfigProperties, LODData[CurrentLODIndex]->WeightMaps, GetDefaultDampingCoefficient());
	LODData[CurrentLODIndex]->Update(Solver, this);
}

void FDeformableSimulationFlesh::UpdateNormals()
{
	LODData[CurrentLODIndex]->UpdateNormals(Solver);
}

int32 FDeformableSimulationFlesh::GetNumParticles(int32 InLODIndex) const
{
	return LODData.IsValidIndex(InLODIndex) ? LODData[InLODIndex]->NumParticles : 0;
}

int32 FDeformableSimulationFlesh::GetParticleRangeId(int32 InLODIndex) const
{
	return LODData.IsValidIndex(InLODIndex) ? LODData[InLODIndex]->SolverData.ParticleRangeId : INDEX_NONE;
}

const FTriangleMesh& FDeformableSimulationFlesh::GetTriangleMesh() const
{
	static const FTriangleMesh EmptyTriangleMesh;

	return LODData.IsValidIndex(CurrentLODIndex) ? LODData[CurrentLODIndex]->NoOffsetTriangleMesh : EmptyTriangleMesh;
}

const FTriangleMesh* FDeformableSimulationFlesh::GetTriangleMesh(int32 InLODIndex) const
{
	return LODData.IsValidIndex(InLODIndex) && LODData[InLODIndex]->NumParticles > 0 ? &LODData[InLODIndex]->NoOffsetTriangleMesh : nullptr;
}

void FDeformableSimulationFlesh::PushFrameInputs(const Softs::FUnifiedDeformableInputBuffer& Buffer)
{
	const int32 SolverGroupId = static_cast<int32>(GetGroupId());
	if (!Buffer.MuscleActivationPerGroup.IsValidIndex(SolverGroupId))
	{
		return;
	}
	FDeformableFleshConstraints* const FleshConstraints =
		Solver ? Solver->GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(FDeformableSimulationBase::GetParticleRangeId()) : nullptr;
	if (!FleshConstraints)
	{
		return;
	}
	const Softs::FUnifiedDeformableInputBuffer::FMuscleActivationOverride& ModelOverride = Buffer.MuscleActivationPerGroup[SolverGroupId];
	FleshConstraints->PushMuscleOverride(ModelOverride.MuscleIndices, ModelOverride.MuscleActivation);
}

}  // End namespace Chaos
