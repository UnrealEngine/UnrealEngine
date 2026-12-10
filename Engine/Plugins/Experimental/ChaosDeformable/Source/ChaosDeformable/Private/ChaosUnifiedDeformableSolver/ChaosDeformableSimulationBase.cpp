// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#endif
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCollider.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosDeformable/ChaosDeformablePrivate.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDCollisionSpringConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/VelocityField.h"
#include "Chaos/Plane.h"
#include "Chaos/Sphere.h"
#include "Chaos/Capsule.h"
#include "Chaos/Convex.h"
#include "Chaos/TaperedCapsule.h"
#include "Chaos/TaperedCylinder.h"
#include "Chaos/Levelset.h"
#include "Chaos/ImplicitObjectUnion.h"
#include "Chaos/WeightedLatticeImplicitObject.h"
#include "Chaos/MLLevelset.h"
#include "Chaos/SkinnedTriangleMesh.h"
#include "Containers/ArrayView.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "HAL/IConsoleManager.h"
#include "ClothingSimulation.h"

namespace Chaos
{
using namespace Softs;

FDeformableSimulationBase::FDeformableSimulationBase(
	FDeformableSimulationConfig* InConfig,
	TArray<FDeformableSimulationCollider*>&& InColliders,
	uint32 InGroupId)
	: Colliders(MoveTemp(InColliders))
	, GroupId(InGroupId)
{
	SetConfig(InConfig);
}

FDeformableSimulationBase::~FDeformableSimulationBase()
{
	// If the PropertyCollection is owned by this object, so does the current config object
	if (PropertyCollection.IsValid())
	{
		delete Config;
	}
}

void FDeformableSimulationBase::SetConfig(FDeformableSimulationConfig* InConfig)
{
	// If the PropertyCollection is owned by this object, so does the current config object
	if (PropertyCollection.IsValid())
	{
		delete Config;
		PropertyCollection.Reset();
	}

	if (InConfig)
	{
		Config = InConfig;
	}
	else
	{
		// Create a default empty config object for coherence
		PropertyCollection = MakeShared<FManagedArrayCollection>();
		Config = new FDeformableSimulationConfig({ PropertyCollection });
	}
}

void FDeformableSimulationBase::Add(Softs::FUnifiedDeformableSolver* InSolver)
{
	check(InSolver);

	// Can't add a deformable twice to the same solver
	check(!Solver);

	Solver = InSolver;
	CurrentLODIndex = INDEX_NONE;

	// Colliders must be added before the LOD constraints are created
	for (FDeformableSimulationCollider* const Collider : Colliders)
	{
		Collider->Add(Solver, this);
	}

	AddLODData();
}

void FDeformableSimulationBase::Remove()
{
	for (FDeformableSimulationCollider* const Collider : Colliders)
	{
		Collider->Remove(Solver, this);
	}

	// Reset each LOD's solver data so a subsequent Add starts from a clean state.
	RemoveLODData();

	Solver = nullptr;
	CurrentLODIndex = INDEX_NONE;
}

TVec3<FRealSingle> FDeformableSimulationBase::GetGravity() const
{
	check(Solver);
	const FDeformableSoftBodyConstraints* const Constraints = Solver->FindSoftBodyDeformableConstraints(GetParticleRangeId());
	if (const Softs::FExternalForces* const ExternalForces = Constraints ? Constraints->GetExternalForces().Get() : nullptr)
	{
		return ExternalForces->GetGravity();
	}
	else
	{
		return TVec3<FRealSingle>(0.f, 0.f, Softs::FExternalForces::DefaultGravityZOverride);
	}
}

void FDeformableSimulationBase::UpdateReferenceSpaceTransform()
{
	if (GetMesh())
	{
		ReferenceSpaceTransform = GetMesh()->GetReferenceBoneTransform();
		ReferenceSpaceTransform.SetScale3D(FVec3(1.f));
		RotationReferenceBoneTransform = GetMesh()->GetRotationReferenceBoneTransform();
		RotationReferenceBoneTransform.SetScale3D(FVec3(1.f));
	}
}

FAABB3 FDeformableSimulationBase::CalculateBoundingBox() const
{
	check(Solver);

	// Calculate local space bounding box
	Softs::FSolverAABB3 BoundingBox = Softs::FSolverAABB3::EmptyAABB();

	const TConstArrayView<Softs::FSolverVec3> ParticlePositions = GetParticlePositions();
	for (const Softs::FSolverVec3& ParticlePosition : ParticlePositions)
	{
		BoundingBox.GrowToInclude(ParticlePosition);
	}

	// Return world space bounding box
	return FAABB3(BoundingBox).TransformedAABB(FTransform(FRotation3::Identity, Solver->GetLocalSpaceLocation(), FVector(Solver->GetLocalSpaceScale())));
}

TArray<int32> FDeformableSimulationBase::GetParticleRangeIds() const
{
	TArray<int32> Result;
	for (int32 LODIndex = 0; LODIndex < GetNumLODData(); ++LODIndex)
	{
		Result.Add(GetParticleRangeId(LODIndex));
	}
	return Result;
}

int32 FDeformableSimulationBase::GetNumParticles() const
{
	return GetNumParticles(CurrentLODIndex);
}

FString FDeformableSimulationBase::GetPropertyString(const FName& Property) const
{
	check(Config);
	return Config->GetProperties(CurrentLODIndex).GetStringValue(Property);
}

void FDeformableSimulationBase::PreUpdate()
{
	check(Solver);

	// Exit if the input mesh is missing
	if (!Mesh)
	{
		return;
	}

	for (FDeformableSimulationCollider* const Collider : Colliders)
	{
		Collider->PreUpdate(Solver, this);
	}
}

void FDeformableSimulationBase::Update()
{
	check(Solver);

	// Exit if the input mesh is missing
	if (!Mesh)
	{
		return;
	}

	// Retrieve LOD Index, either from the override, or from the mesh input
	const int32 PrevLODIndex = CurrentLODIndex;
	// An out-of-range mesh LOD (e.g. a render LOD past the simulated LODs) means no simulated LOD
	const int32 RequestedLODIndex = bUseLODIndexOverride && LODIndexOverride >= 0 && LODIndexOverride < GetNumLODData() ? LODIndexOverride : Mesh->GetLODIndex();
	CurrentLODIndex = RequestedLODIndex >= 0 && RequestedLODIndex < GetNumLODData() ? RequestedLODIndex : INDEX_NONE;

	// Update reference space transforms from the mesh's reference bone transforms  TODO: Add override in the style of LODIndexOverride
	FRigidTransform3 OldReferenceSpaceTransform = ReferenceSpaceTransform;
	FRigidTransform3 OldRotationReferenceBoneTransform = RotationReferenceBoneTransform;
	UpdateReferenceSpaceTransform();

	for (FDeformableSimulationCollider* const Collider : Colliders)
	{
		Collider->Update(Solver, this);
	}

	const int32 ParticleRangeId = GetParticleRangeId(CurrentLODIndex);
	if (GetParticleRangeId(PrevLODIndex) == INDEX_NONE && ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	UpdateAnimationInput(PrevLODIndex);
	UpdateLOD(PrevLODIndex);

	const bool bIsValidLOD = CurrentLODIndex != INDEX_NONE && ParticleRangeId != INDEX_NONE;
	if (bIsValidLOD)
	{
		const Softs::FCollectionPropertyFacade& ConfigProperties = GetConfig()->GetProperties(CurrentLODIndex);
		UpdateReferenceVelocity(ConfigProperties, OldReferenceSpaceTransform, OldRotationReferenceBoneTransform);
		UpdateConstraints(ConfigProperties);
	}

	UpdateRequestTimers();

	// Clear the requests only when consumed, so they latch across invalid-LOD frames
	if (bIsValidLOD)
	{
		bNeedsReset = false;
		bNeedsTeleport = false;
	}
}

void FDeformableSimulationBase::PostUpdate()
{
	check(Solver);

	if (CurrentLODIndex != INDEX_NONE)
	{
		UpdateNormals();
	}
}

void FDeformableSimulationBase::UpdateReferenceVelocity(const Softs::FCollectionPropertyFacade& ConfigProperties, FRigidTransform3& InOutOldReferenceSpaceTransform, FRigidTransform3& InOutOldRotationReferenceBoneTransform)
{
	// Set the reference input velocity and deal with teleport & reset; external forces depends on these values, so they must be initialized before then
	EChaosSoftsSimulationSpace VelocityScaleSpace = DeformableSimulationDefault::VelocityScaleSpace;
	FVec3f LinearVelocityScale;
	FRealSingle AngularVelocityScale;
	FRealSingle MaxVelocityScale;
	bool bDisableFictitiousForces = false;
	FVec3f MaxLinearVelocity(DeformableSimulationDefault::MaxVelocity);
	FVec3f MaxLinearAcceleration(DeformableSimulationDefault::MaxAcceleration);
	FRealSingle MaxAngularVelocity = DeformableSimulationDefault::MaxVelocity;
	FRealSingle MaxAngularAcceleration = DeformableSimulationDefault::MaxAcceleration;
	if (bNeedsReset)
	{
		// No reference frame jump, no collider sweep, the particles back to this frame's start pose
		InOutOldReferenceSpaceTransform = ReferenceSpaceTransform;
		InOutOldRotationReferenceBoneTransform = RotationReferenceBoneTransform;
		for (FDeformableSimulationCollider* const Collider : Colliders)
		{
			Collider->ResetStartPose(Solver, this);
		}
		// UpdateAnimationInput set the start pose animation positions of every particle, the previous and interpolated ones are reset too so the substeps don't interpolate from a stale pose
		Solver->ResetStartPose(GetParticleRangeId(CurrentLODIndex), GetNumParticles(CurrentLODIndex));

		// Neutral velocity inputs, the reference frame delta is zero after a reset
		LinearVelocityScale = FVec3f(DeformableSimulationDefault::ResetVelocityScale);
		AngularVelocityScale = DeformableSimulationDefault::ResetVelocityScale;
		MaxVelocityScale = 1.f;
		AppliedReferenceSpaceAngularVelocity = FVec3(0.);
		AppliedReferenceSpaceVelocity = FVec3(0.);
		AppliedRotationBoneVelocity = FVec3(0.);
		bDisableFictitiousForces = true;

		UE_LOGF(LogChaosDeformable, Verbose, "Deformable in group Id %d needs reset.", GroupId);
	}
	else if (bNeedsTeleport)
	{
		// Carry the particles rigidly through the jump, removing all impulse velocity from the last frame
		LinearVelocityScale = FVec3f(DeformableSimulationDefault::TeleportVelocityScale);
		AngularVelocityScale = DeformableSimulationDefault::TeleportVelocityScale;
		MaxVelocityScale = 1.f;
		AppliedReferenceSpaceAngularVelocity = FVec3(0.);
		AppliedReferenceSpaceVelocity = FVec3(0.);
		AppliedRotationBoneVelocity = FVec3(0.);
		bDisableFictitiousForces = true; // Otherwise they would apply since the angular velocity scale is below 1

		UE_LOGF(LogChaosDeformable, Verbose, "Deformable in group Id %d needs teleport.", GroupId);
	}
	else
	{
		VelocityScaleSpace = (EChaosSoftsSimulationSpace)GetVelocityScaleSpace(ConfigProperties, (int32)DeformableSimulationDefault::VelocityScaleSpace);
		LinearVelocityScale = GetLinearVelocityScale(ConfigProperties, FVector3f(GetDefaultVelocityScale()));
		AngularVelocityScale = GetAngularVelocityScale(ConfigProperties, GetDefaultVelocityScale());
		MaxVelocityScale = GetMaxVelocityScale(ConfigProperties, DeformableSimulationDefault::MaxVelocityScale);
		MaxLinearVelocity = GetMaxLinearVelocity(ConfigProperties, MaxLinearVelocity);
		MaxLinearAcceleration = GetMaxLinearAcceleration(ConfigProperties, MaxLinearAcceleration);
		MaxAngularVelocity = GetMaxAngularVelocity(ConfigProperties, MaxAngularVelocity);
		MaxAngularAcceleration = GetMaxAngularAcceleration(ConfigProperties, MaxAngularAcceleration);
	}

	const FRealSingle FictitiousAngularScale = GetFictitiousAngularScale(ConfigProperties, DeformableSimulationDefault::FictitiousAngularScale);
	Solver->SetReferenceVelocityScale(
		GroupId,
		InOutOldReferenceSpaceTransform,
		InOutOldRotationReferenceBoneTransform,
		ReferenceSpaceTransform,
		RotationReferenceBoneTransform,
		AppliedReferenceSpaceVelocity,
		AppliedRotationBoneVelocity,
		AppliedReferenceSpaceAngularVelocity,
		VelocityScaleSpace,
		LinearVelocityScale,
		MaxLinearVelocity,
		MaxLinearAcceleration,
		AngularVelocityScale,
		MaxAngularVelocity,
		MaxAngularAcceleration,
		FictitiousAngularScale,
		MaxVelocityScale,
		bDisableFictitiousForces);

	if (bNeedsReset || bNeedsTeleport)
	{
		// Record this frame's velocity as zero
		AppliedReferenceSpaceAngularVelocity = FVec3(0.);
		AppliedReferenceSpaceVelocity = FVec3(0.);
		AppliedRotationBoneVelocity = FVec3(0.);
	}
}

void FDeformableSimulationBase::UpdateRequestTimers()
{
#if CHAOS_DEBUG_DRAW
	if (bNeedsReset)
	{
		TimeSinceLastReset = 0.f;
		TimeSinceLastTeleport = 0.f;
	}
	else if (bNeedsTeleport)
	{
		TimeSinceLastReset += Solver->GetDeltaTime();
		TimeSinceLastTeleport = 0.f;
	}
	else
	{
		TimeSinceLastReset += Solver->GetDeltaTime();
		TimeSinceLastTeleport += Solver->GetDeltaTime();
	}
#endif
}

TArray<FClothComplexColliders*> FDeformableSimulationBase::GatherComplexColliders() const
{
	TArray<FClothComplexColliders*> ComplexColliders;
	for (const FDeformableSimulationCollider* const Collider : Colliders)
	{
		check(Collider);
		for (FDeformableSimulationCollider::ECollisionDataType CollisionType : TEnumRange<FDeformableSimulationCollider::ECollisionDataType>())
		{
			const int32 CollisionRangeId = Collider->GetCollisionRangeId(Solver, this, CollisionType);
			if (FClothComplexColliders* const ComplexCollider = Solver->GetComplexColliders(CollisionRangeId))
			{
				ComplexColliders.Add(ComplexCollider);
			}
		}
	}
	return ComplexColliders;
}

int32 FDeformableSimulationBase::GetValidatedParticleRangeId(int32& OutLODIndex) const
{
	if (!Solver || CurrentLODIndex == INDEX_NONE)
	{
		return INDEX_NONE;
	}
	OutLODIndex = CurrentLODIndex;
	return GetParticleRangeId(OutLODIndex);
}

template<typename T>
TConstArrayView<T> FDeformableSimulationBase::GetSolverParticleData(
	TFunctionRef<TConstArrayView<T>(const FUnifiedDeformableSolver*, int32)> GetDataFunc) const
{
	int32 LODIndex = INDEX_NONE;
	const int32 ParticleRangeId = GetValidatedParticleRangeId(LODIndex);
	if (ParticleRangeId == INDEX_NONE)
	{
		return TConstArrayView<T>();
	}
	return GetDataFunc(Solver, ParticleRangeId);
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetAnimationPositions() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetAnimationPositionsView(Id); });
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetOldAnimationPositions() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetOldAnimationPositionsView(Id); });
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetAnimationVelocities() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetAnimationVelocitiesView(Id); });
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetAnimationNormals() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetAnimationNormalsView(Id); });
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetParticlePositions() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetParticleXsView(Id); });
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetParticleNormals() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetNormalsView(Id); });
}

TConstArrayView<Softs::FSolverVec3> FDeformableSimulationBase::GetParticleVelocities() const
{
	return GetSolverParticleData<FSolverVec3>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetParticleVsView(Id); });
}

TConstArrayView<Softs::FSolverReal> FDeformableSimulationBase::GetParticleInvMasses() const
{
	return GetSolverParticleData<FSolverReal>(
		[](const FUnifiedDeformableSolver* S, int32 Id) { return S->GetParticleInvMassesView(Id); });
}
#if CHAOS_DEBUG_DRAW
static FLinearColor PseudoRandomColor(int32 NumColorRotations)
{
	constexpr uint8 Spread = 157;
	uint8 Seed = Spread;
	NumColorRotations = FMath::Abs(NumColorRotations);
	for (int32 Rotation = 0; Rotation < NumColorRotations; ++Rotation)
	{
		Seed += Spread;
	}
	return FLinearColor::MakeFromHSV8(Seed, 180, 140);
}

void FDeformableSimulationBase::DebugDrawPhysMeshWired(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();

	for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
	{
		const TVec3<int32>& Element = Elements[ElementIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.X]);
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Y]);
		const FVector Pos2 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Z]);

		const bool bIsKinematic0 = (InvMasses[Element.X] == (Softs::FSolverReal)0.);
		const bool bIsKinematic1 = (InvMasses[Element.Y] == (Softs::FSolverReal)0.);
		const bool bIsKinematic2 = (InvMasses[Element.Z] == (Softs::FSolverReal)0.);

		Draw.SetColor(bIsKinematic0 && bIsKinematic1 ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawLine(Pos0, Pos1);
		Draw.SetColor(bIsKinematic1 && bIsKinematic2 ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawLine(Pos1, Pos2);
		Draw.SetColor(bIsKinematic2 && bIsKinematic0 ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawLine(Pos2, Pos0);
	}
}

void FDeformableSimulationBase::AppendColoredMeshData(FDeformableDebugDrawMesh& OutMesh, const TFunctionRef<FColor(int32 ElementIndex, int32 VertexIndex)>& ColorFunc, const FUnifiedDeformableDebugDrawParams& Params) const
{
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();

	for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
	{
		const TVec3<int32>& Element = Elements[ElementIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.X]);
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Y]);
		const FVector Pos2 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Z]);
		const FVector Normal = FVector::CrossProduct(Pos2 - Pos0, Pos1 - Pos0).GetSafeNormal();

		OutMesh.AddTriangle(Pos0, Pos1, Pos2, Normal,
			ColorFunc(ElementIndex, Element.X),
			ColorFunc(ElementIndex, Element.Y),
			ColorFunc(ElementIndex, Element.Z));
	}
}

void FDeformableSimulationBase::AppendPhysMeshShaded(FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& Params) const
{
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();
	AppendColoredMeshData(OutMesh,
		[&InvMasses](int32 /*ElementIndex*/, int32 VertexIndex)
		{
			return InvMasses[VertexIndex] == (Softs::FSolverReal)0. ? FColor::Purple : FColor::White;
		}, Params);
}

void FDeformableSimulationBase::AppendWeightMapMesh(FDeformableDebugDrawMesh& OutMesh, const FString& WeightMapName, const FUnifiedDeformableDebugDrawParams& Params) const
{
	const TConstArrayView<FRealSingle> WeightMap = GetWeightMapByName(WeightMapName);
	const bool bHasWeightMap = !WeightMap.IsEmpty() && WeightMap.Num() == GetNumParticles();
	AppendColoredMeshData(OutMesh,
		[&WeightMap, bHasWeightMap](int32 /*ElementIndex*/, int32 VertexIndex)
		{
			return bHasWeightMap
				? FLinearColor::LerpUsingHSV(FLinearColor::Black, FLinearColor::White, WeightMap[VertexIndex]).ToFColor(true)
				: FColor::Black;
		}, Params);
}

void FDeformableSimulationBase::AppendSelfCollisionLayersMesh(FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& Params) const
{
	const TConstArrayView<int32> LayerMap = GetFaceIntMapByProperty(Softs::FPBDCollisionSpringConstraints::SelfCollisionLayersName);
	const int32 NumElements = GetTriangleMesh().GetElements().Num();
	const bool bHasLayerMap = !LayerMap.IsEmpty() && LayerMap.Num() == NumElements;
	AppendColoredMeshData(OutMesh,
		[&LayerMap, bHasLayerMap](int32 ElementIndex, int32 /*VertexIndex*/)
		{
			return (bHasLayerMap && LayerMap[ElementIndex] != INDEX_NONE)
				? PseudoRandomColor(LayerMap[ElementIndex]).ToFColor(true)
				: FColor(128, 128, 128);
		}, Params);
}

void FDeformableSimulationBase::DebugDrawAnimMeshWired(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	const TConstArrayView<Softs::FSolverVec3> AnimPositions = GetAnimationPositions();

	for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
	{
		const TVec3<int32>& Element = Elements[ElementIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, AnimPositions[Element.X]);
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, AnimPositions[Element.Y]);
		const FVector Pos2 = DeformableDebugDraw::GetWorldPosition(Params, AnimPositions[Element.Z]);
		DeformableDebugDraw::DrawWireTriangle(Handle, Pos0, Pos1, Pos2);
	}
}

void FDeformableSimulationBase::DebugDrawParticleIndices(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();

	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		Draw.SetColor(InvMasses[ParticleIndex] == (Softs::FSolverReal)0. ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawText3d(FString::Printf(TEXT("%d"), ParticleIndex), Position);
	}
}

void FDeformableSimulationBase::DebugDrawParticleMass(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();

	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		const Softs::FSolverReal Mass = InvMasses[ParticleIndex] > (Softs::FSolverReal)0. ? (Softs::FSolverReal)1. / InvMasses[ParticleIndex] : (Softs::FSolverReal)0.;
		Draw.SetColor(InvMasses[ParticleIndex] == (Softs::FSolverReal)0. ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawText3d(FString::Printf(TEXT("%.2f"), Mass), Position);
	}
}

void FDeformableSimulationBase::DebugDrawElementIndices(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();

	for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
	{
		const TVec3<int32>& Element = Elements[ElementIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Centroid = DeformableDebugDraw::GetWorldPosition(Params,
			(Positions[Element.X] + Positions[Element.Y] + Positions[Element.Z]) / (Softs::FSolverReal)3.);
		Draw.DrawText3d(FString::Printf(TEXT("%d"), ElementIndex), Centroid);
	}
}

void FDeformableSimulationBase::DebugDrawPointNormals(const Chaos::FDebugDrawHandle& Handle, float NormalLength, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverVec3> Normals = GetParticleNormals();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();

	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		const FVector NormalEnd = Position + FVector(Normals[ParticleIndex]) * NormalLength * Solver->GetLocalSpaceScale();
		Draw.SetColor(InvMasses[ParticleIndex] == (Softs::FSolverReal)0. ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawLine(Position, NormalEnd);
	}
}

void FDeformableSimulationBase::DebugDrawPointVelocities(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	constexpr Softs::FSolverReal DebugVelocityScale = (Softs::FSolverReal)1. / (Softs::FSolverReal)60.;

	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverVec3> Velocities = GetParticleVelocities();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();

	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		const FVector VelocityEnd = Position + FVector(Velocities[ParticleIndex]) * DebugVelocityScale * Solver->GetLocalSpaceScale();
		Draw.SetColor(InvMasses[ParticleIndex] == (Softs::FSolverReal)0. ? DeformableDebugDraw::KinematicColor : FLinearColor::Yellow);
		Draw.DrawLine(Position, VelocityEnd);
	}
}

void FDeformableSimulationBase::DebugDrawAnimNormals(const Chaos::FDebugDrawHandle& Handle, float NormalLength, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> AnimPositions = GetAnimationPositions();
	const TConstArrayView<Softs::FSolverVec3> AnimNormals = GetAnimationNormals();

	for (int32 ParticleIndex = 0; ParticleIndex < AnimPositions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, AnimPositions[ParticleIndex]);
		const FVector NormalEnd = Position + FVector(AnimNormals[ParticleIndex]) * NormalLength * Solver->GetLocalSpaceScale();
		Draw.DrawLine(Position, NormalEnd);
	}
}

void FDeformableSimulationBase::DebugDrawGravity(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();
	const FDeformableSoftBodyConstraints* const Constraints = Solver->FindSoftBodyDeformableConstraints(ParticleRangeId);
	const Softs::FExternalForces* const ExternalForces = Constraints ? Constraints->GetExternalForces().Get() : nullptr;
	const FVector DebugGravity(GetGravity());

	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (InvMasses[ParticleIndex] == (Softs::FSolverReal)0.)
		{
			continue;
		}
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		const FVector ParticleGravity = ExternalForces ? FVector(ExternalForces->GetScaledGravity(ParticleIndex)) : DebugGravity;
		Draw.DrawLine(Position, Position + ParticleGravity * Solver->GetLocalSpaceScale());
	}
}

void FDeformableSimulationBase::DebugDrawOpenEdges(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const FTriangleMesh& TriMesh = GetTriangleMesh();
	const TArray<TVec2<int32>>& Edges = TriMesh.GetSegmentMesh().GetElements();
	const TArray<TVec2<int32>>& EdgeToFaces = TriMesh.GetEdgeToFaces();
	const TConstArrayView<Softs::FSolverVec3> AnimPositions = GetAnimationPositions();

	for (int32 EdgeIdx = 0; EdgeIdx < EdgeToFaces.Num(); ++EdgeIdx)
	{
		if (EdgeToFaces[EdgeIdx][0] != INDEX_NONE && EdgeToFaces[EdgeIdx][1] != INDEX_NONE)
		{
			continue;
		}
		const TVec2<int32>& Edge = Edges[EdgeIdx];
		if (!DeformableDebugDrawFilter::ShouldDrawEdge(Params.Filter, Edge[0], Edge[1]))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, AnimPositions[Edge[0]]);
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, AnimPositions[Edge[1]]);
		Draw.DrawLine(Pos0, Pos1);
	}
}

void FDeformableSimulationBase::DebugDrawLocalSpace(const Chaos::FDebugDrawHandle& Handle) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	auto DrawAxis = [&Draw](const FVector& Origin, const FVector& Direction, const FLinearColor& Color, float Length)
	{
		Draw.SetColor(Color);
		Draw.DrawLine(Origin, Origin + Direction * Length);
	};

	const FVector RefOrigin = GetReferenceSpaceTransform().GetLocation();
	const FQuat RefRotation(GetReferenceBoneSpaceRotation());
	const float RefAxisLength = 10.f * Solver->GetLocalSpaceScale();

	DrawAxis(RefOrigin, RefRotation.RotateVector(FVector::XAxisVector), FLinearColor::Red, RefAxisLength);
	DrawAxis(RefOrigin, RefRotation.RotateVector(FVector::YAxisVector), FLinearColor::Green, RefAxisLength);
	DrawAxis(RefOrigin, RefRotation.RotateVector(FVector::ZAxisVector), FLinearColor::Blue, RefAxisLength);

	if (GetMesh())
	{
		// Draw the bone providing the reference space rotation, linked to the reference space it applies to
		if (GetMesh()->GetRotationReferenceBoneIndex() != INDEX_NONE)
		{
			const FVector RotationBoneOrigin = RotationReferenceBoneTransform.GetLocation();
			const FQuat RotationBoneRotation = RotationReferenceBoneTransform.GetRotation();
			DrawAxis(RotationBoneOrigin, RotationBoneRotation.RotateVector(FVector::XAxisVector), FLinearColor::Red, 0.5f * RefAxisLength);
			DrawAxis(RotationBoneOrigin, RotationBoneRotation.RotateVector(FVector::YAxisVector), FLinearColor::Green, 0.5f * RefAxisLength);
			DrawAxis(RotationBoneOrigin, RotationBoneRotation.RotateVector(FVector::ZAxisVector), FLinearColor::Blue, 0.5f * RefAxisLength);
			Draw.SetColor(FLinearColor::White);
			Draw.DrawLine(RefOrigin, RotationBoneOrigin);
			Draw.DrawText3d(GetMesh()->GetReferenceBoneName().ToString() + TEXT(" (T)"), RefOrigin + FVector(2.));
			Draw.DrawText3d(GetMesh()->GetRotationReferenceBoneName().ToString() + TEXT(" (R)"), RotationBoneOrigin + FVector(2.));
		}
		else
		{
			Draw.SetColor(FLinearColor::White);
			Draw.DrawText3d(GetMesh()->GetReferenceBoneName().ToString(), RefOrigin + FVector(2.));
		}
	}
}

void FDeformableSimulationBase::DebugDrawVelocityScale(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	if (GetParticleRangeId() == INDEX_NONE)
	{
		return;
	}

	const FRigidTransform3& ReferenceTransform = GetReferenceSpaceTransform();
	const EChaosSoftsSimulationSpace VelocityScaleSpace = (EChaosSoftsSimulationSpace)GetVelocityScaleSpace(GetConfig()->GetProperties(CurrentLODIndex), (int32)DeformableSimulationDefault::VelocityScaleSpace);
	const FQuat VelocityScaleSpaceRotation =
		VelocityScaleSpace == EChaosSoftsSimulationSpace::WorldSpace ? FQuat::Identity :
		VelocityScaleSpace == EChaosSoftsSimulationSpace::ComponentSpace ? FQuat(Solver->GetLocalSpaceRotation()) :
		FQuat(GetReferenceBoneSpaceRotation());

	const FVector Origin = ReferenceTransform.GetLocation();
	const FVector OriginalVelocity = Params.VelocityScaleLength * DeformableDebugDraw::GetWorldVector(Params, Solver->GetOriginalReferenceSpaceVelocity(GroupId));
	const FVector AppliedVelocity = Params.VelocityScaleLength * DeformableDebugDraw::GetWorldVector(Params, Solver->GetAppliedReferenceSpaceVelocity(GroupId));
	constexpr float OriginalColorScale = 0.5f;  // The original velocities are drawn lighter

	Draw.SetColor(FLinearColor::White);
	Draw.DrawLine(Origin, Origin + AppliedVelocity);
	Draw.SetColor(FLinearColor::White * OriginalColorScale);
	Draw.DrawLine(Origin, Origin + OriginalVelocity);

	const FVector Axes[3] = { VelocityScaleSpaceRotation.GetAxisX(), VelocityScaleSpaceRotation.GetAxisY(), VelocityScaleSpaceRotation.GetAxisZ() };
	const FLinearColor AxisColors[3] = { FLinearColor::Red, FLinearColor::Green, FLinearColor::Blue };
	for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
	{
		const FReal Applied = FVector::DotProduct(AppliedVelocity, Axes[AxisIndex]);
		const FReal Original = FVector::DotProduct(OriginalVelocity, Axes[AxisIndex]);
		Draw.SetColor(AxisColors[AxisIndex]);
		Draw.DrawLine(Origin, Origin + Applied * Axes[AxisIndex]);
		if (Original > Applied)
		{
			Draw.SetColor(AxisColors[AxisIndex] * OriginalColorScale);
			Draw.DrawLine(Origin + Applied * Axes[AxisIndex], Origin + Original * Axes[AxisIndex]);
		}
	}

	Draw.SetColor(FLinearColor::Yellow * OriginalColorScale);
	Draw.DrawLine(Origin, Origin + FVector(Solver->GetOriginalReferenceSpaceAngularVelocity(GroupId)));
	Draw.SetColor(FLinearColor::Yellow);
	Draw.DrawLine(Origin, Origin + FVector(Solver->GetAppliedReferenceSpaceAngularVelocity(GroupId)));
}

void FDeformableSimulationBase::DebugDrawTeleportReset(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	// Compute color based on teleport/reset timing
	FLinearColor Color;
	constexpr FRealSingle ColorHysteresis = .25f;
	if (GetTimeSinceLastReset() <= GetTimeSinceLastTeleport())
	{
		// Blend from Red to White as time approaches ColorHysteresis
		Color.R = 1.f;
		Color.A = 1.f;
		Color.G = Color.B = GetTimeSinceLastReset() == 0.f ? 0.f : FMath::Clamp(.5f * (GetTimeSinceLastReset() / ColorHysteresis + 1.f), 0.f, 1.f);
	}
	else
	{
		// Blend from Green to White as time approaches ColorHysteresis
		Color.G = 1.f;
		Color.A = 1.f;
		Color.R = Color.B = GetTimeSinceLastTeleport() == 0.f ? 0.f : FMath::Clamp(.5f * (GetTimeSinceLastTeleport() / ColorHysteresis + 1.f), 0.f, 1.f);
	}

	Draw.SetColor(Color);

	const TConstArrayView<TVec3<int32>> Elements = GetTriangleMesh().GetElements();
	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();

	for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
	{
		const TVec3<int32>& Element = Elements[ElementIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Element.X, Element.Y, Element.Z))
		{
			continue;
		}
		const FVector Pos0 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.X]);
		const FVector Pos1 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Y]);
		const FVector Pos2 = DeformableDebugDraw::GetWorldPosition(Params, Positions[Element.Z]);
		DeformableDebugDraw::DrawWireTriangle(Handle, Pos0, Pos1, Pos2);
	}
}

void FDeformableSimulationBase::DebugDrawMaxDistancesAsNumbers(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	const FDeformableSoftBodyConstraints* const Constraints = Solver->FindSoftBodyDeformableConstraints(ParticleRangeId);
	const FDeformableClothConstraints* const ClothConstraints = Constraints ? Constraints->Cast<FDeformableClothConstraints>() : nullptr;
	const Softs::FPBDSphericalConstraint* const MaxDistanceConstraint = ClothConstraints ? ClothConstraints->GetMaximumDistanceConstraints().Get() : nullptr;
	if (!MaxDistanceConstraint)
	{
		return;
	}

	const TConstArrayView<Softs::FSolverVec3> Positions = GetParticlePositions();
	const TConstArrayView<Softs::FSolverReal> InvMasses = GetParticleInvMasses();
	const Softs::FSolverReal DistanceScale = MaxDistanceConstraint->GetScale() * (Softs::FSolverReal)Solver->GetLocalSpaceScale();

	for (int32 ParticleIndex = 0; ParticleIndex < Positions.Num(); ++ParticleIndex)
	{
		if (!DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, ParticleIndex))
		{
			continue;
		}
		const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[ParticleIndex]);
		const Softs::FSolverReal MaxDistance = MaxDistanceConstraint->GetMaxDistance(ParticleIndex) * DistanceScale;
		Draw.SetColor(InvMasses[ParticleIndex] == (Softs::FSolverReal)0. ? DeformableDebugDraw::KinematicColor : DeformableDebugDraw::DynamicColor);
		Draw.DrawText3d(FString::Printf(TEXT("%.1f"), MaxDistance), Position);
	}
}

void FDeformableSimulationBase::DebugDrawLocalSpaceBoneNames(const Chaos::FDebugDrawHandle& Handle) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const int32 ParticleRangeId = GetParticleRangeId();
	if (ParticleRangeId == INDEX_NONE)
	{
		return;
	}

	if (GetMesh())
	{
		const FRigidTransform3& RefTransform = GetReferenceSpaceTransform();
		Draw.SetColor(FLinearColor::White);
		Draw.DrawText3d(GetMesh()->GetReferenceBoneName().ToString(), RefTransform.GetLocation());
	}
}

namespace CollisionVis
{
	static void DrawCollisionSphere(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::TSphere<::Chaos::FReal, 3>& Sphere,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const FVector Center = Position + Rotation.RotateVector(Scale * FVector(Sphere.GetCenterf()));
		const double Radius = Sphere.GetRadiusf() * Scale;
		DeformableDebugDraw::DrawWireSphere(Handle,Center, Radius);
	}

	static void DrawCollisionBox(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FAABB3& Box,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		// Transform 8 corners to world space
		auto TransformPoint = [&](const FVector& LocalPoint) -> FVector
		{
			return Position + Rotation.RotateVector(Scale * LocalPoint);
		};

		const FVector MinPt = Box.Min();
		const FVector MaxPt = Box.Max();
		const FVector Corners[8] =
		{
			TransformPoint(FVector(MinPt.X, MinPt.Y, MinPt.Z)),
			TransformPoint(FVector(MaxPt.X, MinPt.Y, MinPt.Z)),
			TransformPoint(FVector(MaxPt.X, MaxPt.Y, MinPt.Z)),
			TransformPoint(FVector(MinPt.X, MaxPt.Y, MinPt.Z)),
			TransformPoint(FVector(MinPt.X, MinPt.Y, MaxPt.Z)),
			TransformPoint(FVector(MaxPt.X, MinPt.Y, MaxPt.Z)),
			TransformPoint(FVector(MaxPt.X, MaxPt.Y, MaxPt.Z)),
			TransformPoint(FVector(MinPt.X, MaxPt.Y, MaxPt.Z)),
		};
		// Bottom face
		Draw.DrawLine(Corners[0], Corners[1]);
		Draw.DrawLine(Corners[1], Corners[2]);
		Draw.DrawLine(Corners[2], Corners[3]);
		Draw.DrawLine(Corners[3], Corners[0]);
		// Top face
		Draw.DrawLine(Corners[4], Corners[5]);
		Draw.DrawLine(Corners[5], Corners[6]);
		Draw.DrawLine(Corners[6], Corners[7]);
		Draw.DrawLine(Corners[7], Corners[4]);
		// Vertical edges
		Draw.DrawLine(Corners[0], Corners[4]);
		Draw.DrawLine(Corners[1], Corners[5]);
		Draw.DrawLine(Corners[2], Corners[6]);
		Draw.DrawLine(Corners[3], Corners[7]);
	}

	static void DrawCollisionCapsule(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FCapsule& Capsule,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const double Radius = Scale * Capsule.GetRadiusf();
		const FVector Center = Position + Rotation.RotateVector(Scale * FVector(Capsule.GetCenterf()));
		const FVector Axis = Rotation.RotateVector(Capsule.GetAxis());
		const double HalfHeight = Scale * Capsule.GetHeightf() * 0.5;

		// Draw hemispheres at each end
		const FVector Top = Center + Axis * HalfHeight;
		const FVector Bottom = Center - Axis * HalfHeight;
		DeformableDebugDraw::DrawWireSphere(Handle,Top, Radius, 8);
		DeformableDebugDraw::DrawWireSphere(Handle,Bottom, Radius, 8);

		// Draw 4 connecting lines
		FVector Perp0, Perp1;
		Axis.FindBestAxisVectors(Perp0, Perp1);
		Draw.DrawLine(Top + Perp0 * Radius, Bottom + Perp0 * Radius);
		Draw.DrawLine(Top - Perp0 * Radius, Bottom - Perp0 * Radius);
		Draw.DrawLine(Top + Perp1 * Radius, Bottom + Perp1 * Radius);
		Draw.DrawLine(Top - Perp1 * Radius, Bottom - Perp1 * Radius);
	}

	static void DrawCollisionTaperedCylinder(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FTaperedCylinder& TC,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const double Radius1 = Scale * TC.GetRadius1();
		const double Radius2 = Scale * TC.GetRadius2();
		const FVector Pos1 = Position + Rotation.RotateVector(Scale * TC.GetX1());
		const FVector Pos2 = Position + Rotation.RotateVector(Scale * TC.GetX2());
		DeformableDebugDraw::DrawWireTaperedCylinder(Handle, Pos1, Pos2, Radius1, Radius2, 12);
	}

	static void DrawCollisionTaperedCapsule(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FTaperedCapsule& TC,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const FVector X1 = Position + Rotation.RotateVector(Scale * TC.GetX1());
		const FVector X2 = Position + Rotation.RotateVector(Scale * TC.GetX2());
		const double R1 = TC.GetRadius1() * Scale;
		const double R2 = TC.GetRadius2() * Scale;
		DeformableDebugDraw::DrawWireSphere(Handle,X1, R1, 8);
		DeformableDebugDraw::DrawWireSphere(Handle,X2, R2, 8);
		DeformableDebugDraw::DrawWireTaperedCylinder(Handle, X1, X2, R1, R2, 12);
	}

	static void DrawCollisionConvex(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FConvex& Convex,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const TArray<::Chaos::FConvex::FVec3Type>& Vertices = Convex.GetVertices();
		const int32 NumPlanes = Convex.NumPlanes();

		// Draw edges by iterating face half-edges
		for (int32 PlaneIndex = 0; PlaneIndex < NumPlanes; ++PlaneIndex)
		{
			const int32 NumFaceVerts = Convex.NumPlaneVertices(PlaneIndex);
			for (int32 VertexIdx = 0; VertexIdx < NumFaceVerts; ++VertexIdx)
			{
				const int32 V0 = Convex.GetPlaneVertex(PlaneIndex, VertexIdx);
				const int32 V1 = Convex.GetPlaneVertex(PlaneIndex, (VertexIdx + 1) % NumFaceVerts);
				// Only draw edges where V0 < V1 to avoid duplicates
				if (V0 < V1)
				{
					const FVector P0 = Position + Rotation.RotateVector(Scale * FVector(Vertices[V0]));
					const FVector P1 = Position + Rotation.RotateVector(Scale * FVector(Vertices[V1]));
					Draw.DrawLine(P0, P1);
				}
			}
		}
	}

	static void DrawCollisionLevelSet(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FLevelSet& LevelSet,
		const FTransform& CombinedTransform, bool bWireframe)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		TArray<FVector3f> Vertices;
		TArray<FIntVector> Tris;
		LevelSet.GetZeroIsosurfaceGridCellFaces(Vertices, Tris);

		if (bWireframe)
		{
			for (const FIntVector& Tri : Tris)
			{
				const FVector P0 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[0]]));
				const FVector P1 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[1]]));
				const FVector P2 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[2]]));
				DeformableDebugDraw::DrawWireTriangle(Handle, P0, P1, P2);
			}
		}
		else
		{
			FDeformableDebugDrawMesh Mesh;
			Mesh.Reserve(Tris.Num());
			for (const FIntVector& Tri : Tris)
			{
				const FVector Pos0 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[0]]));
				const FVector Pos1 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[1]]));
				const FVector Pos2 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[2]]));
				const FVector Normal = FVector::CrossProduct(Pos2 - Pos0, Pos1 - Pos0).GetSafeNormal();
				Mesh.AddTriangle(Pos0, Pos1, Pos2, Normal, FColor::White, FColor::White, FColor::White);
			}
			if (Mesh.GetMaxTriangleIndex() > 0)
			{
				Mesh.DrawTo(Handle);
			}
		}
	}

	static void DrawCollisionSkinnedLevelSet(const Chaos::FDebugDrawHandle& Handle,
		const ::Chaos::TWeightedLatticeImplicitObject<::Chaos::FLevelSet>& SkinnedLevelSet,
		const FQuat& Rotation, const FVector& Position, double Scale, bool bWireframe)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const ::Chaos::FLevelSet* const LevelSet = SkinnedLevelSet.GetEmbeddedObject();
		if (!LevelSet)
		{
			return;
		}

		TArray<FVector3f> Vertices;
		TArray<FIntVector> Tris;
		LevelSet->GetZeroIsosurfaceGridCellFaces(Vertices, Tris);

		const FTransform LocalToWorld(Rotation, Position, FVector(Scale));

		if (bWireframe)
		{
			for (const FIntVector& Tri : Tris)
			{
				const FVector P0 = LocalToWorld.TransformPosition(FVector(SkinnedLevelSet.GetDeformedPoint(FVec3(Vertices[Tri[0]]))));
				const FVector P1 = LocalToWorld.TransformPosition(FVector(SkinnedLevelSet.GetDeformedPoint(FVec3(Vertices[Tri[1]]))));
				const FVector P2 = LocalToWorld.TransformPosition(FVector(SkinnedLevelSet.GetDeformedPoint(FVec3(Vertices[Tri[2]]))));
				DeformableDebugDraw::DrawWireTriangle(Handle, P0, P1, P2);
			}
		}
		else
		{
			FDeformableDebugDrawMesh Mesh;
			Mesh.Reserve(Tris.Num());
			for (const FIntVector& Tri : Tris)
			{
				const FVector Pos0 = LocalToWorld.TransformPosition(FVector(SkinnedLevelSet.GetDeformedPoint(FVec3(Vertices[Tri[0]]))));
				const FVector Pos1 = LocalToWorld.TransformPosition(FVector(SkinnedLevelSet.GetDeformedPoint(FVec3(Vertices[Tri[1]]))));
				const FVector Pos2 = LocalToWorld.TransformPosition(FVector(SkinnedLevelSet.GetDeformedPoint(FVec3(Vertices[Tri[2]]))));
				const FVector Normal = FVector::CrossProduct(Pos2 - Pos0, Pos1 - Pos0).GetSafeNormal();
				Mesh.AddTriangle(Pos0, Pos1, Pos2, Normal, FColor::White, FColor::White, FColor::White);
			}
			if (Mesh.GetMaxTriangleIndex() > 0)
			{
				Mesh.DrawTo(Handle);
			}
		}
	}

	static void DrawCollisionMLLevelSet(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FMLLevelSet& MLLevelSet,
		const FTransform& CombinedTransform, bool bWireframe)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		TArray<FVector3f> Vertices;
		TArray<FIntVector> Tris;
		MLLevelSet.GetZeroIsosurfaceGridCellFaces(Vertices, Tris);

		if (bWireframe)
		{
			for (const FIntVector& Tri : Tris)
			{
				const FVector P0 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[0]]));
				const FVector P1 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[1]]));
				const FVector P2 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[2]]));
				DeformableDebugDraw::DrawWireTriangle(Handle, P0, P1, P2);
			}
		}
		else
		{
			FDeformableDebugDrawMesh Mesh;
			Mesh.Reserve(Tris.Num());
			for (const FIntVector& Tri : Tris)
			{
				const FVector Pos0 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[0]]));
				const FVector Pos1 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[1]]));
				const FVector Pos2 = CombinedTransform.TransformPosition(FVector(Vertices[Tri[2]]));
				const FVector Normal = FVector::CrossProduct(Pos2 - Pos0, Pos1 - Pos0).GetSafeNormal();
				Mesh.AddTriangle(Pos0, Pos1, Pos2, Normal, FColor::White, FColor::White, FColor::White);
			}
			if (Mesh.GetMaxTriangleIndex() > 0)
			{
				Mesh.DrawTo(Handle);
			}
		}
	}

	static void DrawCollisionSkinnedTriangleMesh(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::FSkinnedTriangleMesh& Mesh,
		bool bWireframe)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const TArray<Softs::FSolverVec3>& Positions = Mesh.GetLocalPositions();
		const TConstArrayView<TVec3<int32>> Elements = Mesh.GetTriangleMesh().GetElements();

		if (bWireframe)
		{
			for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
			{
				const TVec3<int32>& Element = Elements[ElementIndex];
				DeformableDebugDraw::DrawWireTriangle(Handle, FVector(Positions[Element[0]]), FVector(Positions[Element[1]]), FVector(Positions[Element[2]]));
			}
		}
		else
		{
			FDeformableDebugDrawMesh DrawMesh;
			DrawMesh.Reserve(Elements.Num());
			for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
			{
				const TVec3<int32>& Element = Elements[ElementIndex];
				const FVector Pos0(Positions[Element[0]]);
				const FVector Pos1(Positions[Element[1]]);
				const FVector Pos2(Positions[Element[2]]);
				const FVector Normal = FVector::CrossProduct(Pos2 - Pos0, Pos1 - Pos0).GetSafeNormal();
				DrawMesh.AddTriangle(Pos0, Pos1, Pos2, Normal, FColor::White, FColor::White, FColor::White);
			}
			if (DrawMesh.GetMaxTriangleIndex() > 0)
			{
				DrawMesh.DrawTo(Handle);
			}
		}
	}

	// Planes are unbounded, so draw a grid patch around the plane origin
	static void DrawCollisionPlane(const Chaos::FDebugDrawHandle& Handle, const ::Chaos::TPlane<::Chaos::FReal, 3>& Plane,
		const FQuat& Rotation, const FVector& Position, double Scale)
	{
		constexpr int32 NumCells = 10;
		constexpr double CellSize = 50.;
		constexpr double HalfSize = 0.5 * NumCells * CellSize;
		Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		const FVector Origin = Position + Rotation.RotateVector(Scale * FVector(Plane.X()));
		FVector Axis0, Axis1;
		Rotation.RotateVector(FVector(Plane.Normal())).FindBestAxisVectors(Axis0, Axis1);
		for (int32 Index = 0; Index <= NumCells; ++Index)
		{
			const double Offset = Index * CellSize - HalfSize;
			Draw.DrawLine(Origin + Offset * Axis0 - HalfSize * Axis1, Origin + Offset * Axis0 + HalfSize * Axis1);
			Draw.DrawLine(Origin + Offset * Axis1 - HalfSize * Axis0, Origin + Offset * Axis1 + HalfSize * Axis0);
		}
	}

	static void DrawCollisionShape(const Chaos::FDebugDrawHandle& Handle, const FImplicitObject* Object,
		const FQuat& Rotation, const FVector& Position, double Scale, bool bWireframe)
	{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		if (!Object)
		{
			return;
		}

		switch (Object->GetType())
		{
		case ImplicitObjectType::Plane:
			DrawCollisionPlane(Handle, Object->GetObjectChecked<::Chaos::TPlane<::Chaos::FReal, 3>>(), Rotation, Position, Scale);
			break;

		case ImplicitObjectType::Sphere:
			DrawCollisionSphere(Handle, Object->GetObjectChecked<::Chaos::TSphere<::Chaos::FReal, 3>>(), Rotation, Position, Scale);
			break;

		case ImplicitObjectType::Box:
			DrawCollisionBox(Handle, Object->GetObjectChecked<::Chaos::TBox<::Chaos::FReal, 3>>().BoundingBox(), Rotation, Position, Scale);
			break;

		case ImplicitObjectType::Capsule:
			DrawCollisionCapsule(Handle, Object->GetObjectChecked<::Chaos::FCapsule>(), Rotation, Position, Scale);
			break;

		case ImplicitObjectType::Union:
			for (const FImplicitObjectPtr& SubObjectPtr : Object->GetObjectChecked<::Chaos::FImplicitObjectUnion>().GetObjects())
			{
				DrawCollisionShape(Handle, SubObjectPtr.GetReference(), Rotation, Position, Scale, bWireframe);
			}
			break;

		case ImplicitObjectType::TaperedCapsule:
			DrawCollisionTaperedCapsule(Handle, Object->GetObjectChecked<::Chaos::FTaperedCapsule>(), Rotation, Position, Scale);
			break;

		case ImplicitObjectType::Convex:
			DrawCollisionConvex(Handle, Object->GetObjectChecked<::Chaos::FConvex>(), Rotation, Position, Scale);
			break;

		case ImplicitObjectType::Transformed:
			if (Object->GetObjectChecked<::Chaos::TImplicitObjectTransformed<::Chaos::FReal, 3>>().GetGeometry()->GetType() == ImplicitObjectType::LevelSet)
			{
				const ::Chaos::TRigidTransform<::Chaos::FReal, 3>& Transform = Object->GetObjectChecked<::Chaos::TImplicitObjectTransformed<::Chaos::FReal, 3>>().GetTransform();
				const FTransform CombinedTransform = Transform * FTransform(Rotation, Position, FVector(Scale));
				const ::Chaos::FLevelSet& LevelSet = Object->GetObjectChecked<::Chaos::TImplicitObjectTransformed<::Chaos::FReal, 3>>().GetGeometry()->GetObjectChecked<::Chaos::FLevelSet>();
				DrawCollisionLevelSet(Handle, LevelSet, CombinedTransform, bWireframe);
			}
			break;

		case (ImplicitObjectType::LevelSet | ImplicitObjectType::IsWeightedLattice):
			DrawCollisionSkinnedLevelSet(Handle,
				Object->GetObjectChecked<::Chaos::TWeightedLatticeImplicitObject<::Chaos::FLevelSet>>(),
				Rotation, Position, Scale, bWireframe);
			break;

		case ImplicitObjectType::MLLevelSet:
			{
				const FTransform CombinedTransform(Rotation, Position);
				DrawCollisionMLLevelSet(Handle, Object->GetObjectChecked<::Chaos::FMLLevelSet>(), CombinedTransform, bWireframe);
			}
			break;

		case ImplicitObjectType::SkinnedTriangleMesh:
			DrawCollisionSkinnedTriangleMesh(Handle, Object->GetObjectChecked<::Chaos::FSkinnedTriangleMesh>(), bWireframe);
			break;

		default:
			// Draw coordinate axes as fallback
			{
				constexpr double AxisLength = 5.;
				const FVector X = Rotation.RotateVector(FVector::XAxisVector) * AxisLength * Scale;
				const FVector Y = Rotation.RotateVector(FVector::YAxisVector) * AxisLength * Scale;
				const FVector Z = Rotation.RotateVector(FVector::ZAxisVector) * AxisLength * Scale;
				Draw.SetColor(FLinearColor::Red);
				Draw.DrawLine(Position, Position + X);
				Draw.SetColor(FLinearColor::Green);
				Draw.DrawLine(Position, Position + Y);
				Draw.SetColor(FLinearColor::Blue);
				Draw.DrawLine(Position, Position + Z);
			}
			break;
		}
	}
} // namespace CollisionVis

void FDeformableSimulationBase::DebugDrawCollision(const Chaos::FDebugDrawHandle& Handle, bool bWireframe) const
{
	if (!Solver)
	{
		return;
	}
	const FVector LocalSpaceLocation = Solver->GetLocalSpaceLocation();
	const double LocalSpaceScale = Solver->GetLocalSpaceScale();
	for (const int32 CollisionRangeId : Solver->GetActiveCollisionRangeIds(GroupId))
	{
		const TConstArrayView<FImplicitObjectPtr> CollisionGeometries = Solver->GetCollisionGeometryView(CollisionRangeId);
		const TConstArrayView<FSolverVec3> Translations = Solver->GetCollisionParticleXsView(CollisionRangeId);
		const TConstArrayView<FSolverRotation3> Rotations = Solver->GetCollisionParticleRsView(CollisionRangeId);
		for (int32 Index = 0; Index < CollisionGeometries.Num(); ++Index)
		{
			const FVector Position = LocalSpaceLocation + LocalSpaceScale * FVector(Translations[Index]);
			CollisionVis::DrawCollisionShape(Handle, CollisionGeometries[Index].GetReference(), FQuat(Rotations[Index]), Position, LocalSpaceScale, bWireframe);
		}
	}
}

#endif // CHAOS_DEBUG_DRAW

}  // End namespace Chaos
