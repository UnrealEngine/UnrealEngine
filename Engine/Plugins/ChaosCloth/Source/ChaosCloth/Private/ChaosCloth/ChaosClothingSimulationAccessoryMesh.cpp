// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosClothingSimulationAccessoryMesh.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "ChaosCloth/ChaosClothingSolverUtils.h"
#include "ChaosCloth/ChaosClothPrivate.h"
#include "ClothingSimulation.h"
#include "ClothVertBoneData.h"
#include "Components/SkinnedMeshComponent.h"
#include "Containers/ArrayView.h"
#if INTEL_ISPC
#include "ChaosClothingSimulationMesh.ispc.generated.h"
#endif

#if INTEL_ISPC
#if !UE_BUILD_SHIPPING || USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING
bool bChaos_SkinPhysicsMesh_ISPC_Enabled = CHAOS_SKIN_PHYSICS_MESH_ISPC_ENABLED_DEFAULT;
FAutoConsoleVariableRef CVarChaosSkinPhysicsMeshISPCEnabled(TEXT("p.Chaos.SkinPhysicsMesh.ISPC"), bChaos_SkinPhysicsMesh_ISPC_Enabled, TEXT("Whether to use ISPC optimizations on skinned physics meshes"));
#endif

static_assert(sizeof(ispc::FVector3f) == sizeof(Chaos::Softs::FSolverVec3), "sizeof(ispc::FVector3f) != sizeof(Chaos::Softs::FSolverVec3)");
static_assert(sizeof(ispc::FVector3f) == sizeof(FVector3f), "sizeof(ispc::FVector3f) != sizeof(FVector3f)");
static_assert(sizeof(ispc::FMatrix44f) == sizeof(FMatrix44f), "sizeof(ispc::FMatrix44f) != sizeof(FMatrix44f)");
static_assert(sizeof(ispc::FTransform3f) == sizeof(FTransform3f), "sizeof(ispc::FTransform3f) != sizeof(FTransform3f)");
static_assert(sizeof(ispc::FClothVertBoneData) == sizeof(FClothVertBoneData), "sizeof(ispc::FClothVertBoneData) != sizeof(Chaos::FClothVertBoneData)");
#endif

DECLARE_CYCLE_STAT(TEXT("Chaos Cloth Skin Physics Mesh"), STAT_ChaosClothSkinPhysicsMesh, STATGROUP_ChaosCloth);

namespace Chaos
{

namespace Private
{
	template<typename InOutVectorType>
	void ApplyMorphTargetInternal(
		float ActiveMorphTargetWeight,
		const TConstArrayView<FVector3f>& MorphTargetPositionDeltas,
		const TConstArrayView<FVector3f>& MorphTargetTangentZDeltas,
		const TConstArrayView<int32>& MorphTargetIndices,
		const TArrayView<InOutVectorType>& InOutPositions,
		const TArrayView<InOutVectorType>& InOutNormals)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FClothingSimulationMesh_ApplyMorphTargetInternal);

		for (int32 Index = 0; Index < MorphTargetIndices.Num(); ++Index)
		{
			const int32 VertexIndex = MorphTargetIndices[Index];
			InOutPositions[VertexIndex] += ActiveMorphTargetWeight * MorphTargetPositionDeltas[Index];
			InOutNormals[VertexIndex] = (InOutNormals[VertexIndex] + ActiveMorphTargetWeight * MorphTargetTangentZDeltas[Index]).GetSafeNormal();
		}
	}

}

FClothingSimulationAccessoryMesh::FClothingSimulationAccessoryMesh(const FClothingSimulationMesh& InMesh, const FName& InAccessoryMeshName)
	: Mesh(InMesh)
	, AccessoryMeshName(InAccessoryMeshName)
{
}

FClothingSimulationAccessoryMesh::~FClothingSimulationAccessoryMesh() = default;

void FClothingSimulationAccessoryMesh::ApplyMorphTarget(
	int32 ActiveMorphTargetIndex,
	float ActiveMorphTargetWeight,
	const TArrayView<Softs::FSolverVec3>& InOutPositions,
	const TArrayView<Softs::FSolverVec3>& InOutNormals) const
{
	const TConstArrayView<FVector3f> MorphTargetPositionDeltas = GetMorphTargetPositionDeltas(ActiveMorphTargetIndex);
	const TConstArrayView<FVector3f> MorphTargetTangentZDeltas = GetMorphTargetTangentZDeltas(ActiveMorphTargetIndex);
	const TConstArrayView<int32> MorphTargetIndices = GetMorphTargetIndices(ActiveMorphTargetIndex);

	if (!FMath::IsNearlyZero(ActiveMorphTargetWeight) && !MorphTargetPositionDeltas.IsEmpty() &&
		MorphTargetPositionDeltas.Num() == MorphTargetTangentZDeltas.Num() &&
		MorphTargetPositionDeltas.Num() == MorphTargetIndices.Num())
	{
		Private::ApplyMorphTargetInternal(ActiveMorphTargetWeight, MorphTargetPositionDeltas, MorphTargetTangentZDeltas, MorphTargetIndices, InOutPositions, InOutNormals);
	}
}

void FClothingSimulationAccessoryMesh::SkinPhysicsMesh(int32 ActiveMorphTargetIndex, float ActiveMorphTargetWeight, const FReal LocalSpaceScale, const FVec3& LocalSpaceLocation, const TArrayView<Softs::FSolverVec3>& OutPositions, const TArrayView<Softs::FSolverVec3>& OutNormals) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FClothingSimulationMesh_SkinPhysicsMesh);
	SCOPE_CYCLE_COUNTER(STAT_ChaosClothSkinPhysicsMesh);
	SCOPE_CYCLE_COUNTER(STAT_ClothSkinPhysMesh);

	FTransform ComponentToLocalSpaceReal = Mesh.GetComponentToWorldTransform();
	ComponentToLocalSpaceReal.AddToTranslation(-LocalSpaceLocation);
	check(LocalSpaceScale > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
	ComponentToLocalSpaceReal.MultiplyScale3D(FVec3(LocalSpaceScaleInv));
	ComponentToLocalSpaceReal.ScaleTranslation(LocalSpaceScaleInv);
	const FTransform3f ComponentToLocalSpace(ComponentToLocalSpaceReal);  // LWC: Now in local space, therefore it is safe to use single precision which is the asset data format

	check(GetNumPoints() == OutPositions.Num());
	const TConstArrayView<FClothVertBoneData> BoneData = GetBoneData();
	TConstArrayView<FVector3f> Positions = GetPositions();
	TConstArrayView<FVector3f> Normals = GetNormals();
	TArray<FVector3f> WritablePositions;
	TArray<FVector3f> WritableNormals;

	const TConstArrayView<FVector3f> MorphTargetPositionDeltas = GetMorphTargetPositionDeltas(ActiveMorphTargetIndex);
	const TConstArrayView<FVector3f> MorphTargetTangentZDeltas = GetMorphTargetTangentZDeltas(ActiveMorphTargetIndex);
	const TConstArrayView<int32> MorphTargetIndices = GetMorphTargetIndices(ActiveMorphTargetIndex);

	if (!FMath::IsNearlyZero(ActiveMorphTargetWeight) && !MorphTargetPositionDeltas.IsEmpty() &&
		MorphTargetPositionDeltas.Num() == MorphTargetTangentZDeltas.Num() &&
		MorphTargetPositionDeltas.Num() == MorphTargetIndices.Num())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FClothingSimulationMesh_SkinPhysicsMesh_MorphTargets);
		// TODO optimize this
		WritablePositions = Positions;
		WritableNormals = Normals;
		Private::ApplyMorphTargetInternal(ActiveMorphTargetWeight, MorphTargetPositionDeltas, MorphTargetTangentZDeltas, MorphTargetIndices, TArrayView<FVector3f>(WritablePositions), TArrayView<FVector3f>(WritableNormals));
		Positions = WritablePositions;
		Normals = WritableNormals;
	}

	ClothingSolverUtils::SkinPhysicsMesh(OutPositions, OutNormals, Positions, Normals, BoneData, Mesh.GetBoneMap(), Mesh.GetRefToLocalMatrices(), ComponentToLocalSpace, *Mesh.GetDebugName());
}


void FClothingSimulationAccessoryMesh::Update(
	const FClothingSimulationSolver* Solver,
	const TArrayView<Softs::FSolverVec3>& OutPositions,
	const TArrayView<Softs::FSolverVec3>& OutNormals,
	int32 ActiveMorphTargetIndex,
	float ActiveMorphTargetWeight) const
{
	check(Solver);
	Update(Solver->GetLocalSpaceScale(), Solver->GetLocalSpaceLocation(), OutPositions, OutNormals, ActiveMorphTargetIndex, ActiveMorphTargetWeight);
}

void FClothingSimulationAccessoryMesh::Update(
	const FReal LocalSpaceScale,
	const FVec3& LocalSpaceLocation,
	const TArrayView<Softs::FSolverVec3>& OutPositions,
	const TArrayView<Softs::FSolverVec3>& OutNormals,
	int32 ActiveMorphTargetIndex,
	float ActiveMorphTargetWeight) const
{
	// Skin current LOD positions
	SkinPhysicsMesh(ActiveMorphTargetIndex, ActiveMorphTargetWeight, LocalSpaceScale, LocalSpaceLocation, OutPositions, OutNormals);
}
}  // End namespace Chaos
