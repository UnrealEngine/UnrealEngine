// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableComponentBase.h"
#include "ChaosDeformableBase/CollisionSources.h"
#include "ChaosDeformableBase/DeformableAssetBase.h"
#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "ChaosDeformableBase/DeformableSkeletalMeshSceneProxy.h"
#include "ClothingSimulationTeleportHelpers.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dataflow/DataflowSimulationManager.h"
#include "HAL/IConsoleManager.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PSOPrecache.h"
#include "PSOPrecacheComponent.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "Stats/Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableComponentBase)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableComponent, Log, All);

namespace UE::Chaos::Deformable::Private
{
	// If the console variable doesn't exist, default to simulation enabled
	static bool IsClothPhysicsEnabled()
	{
		static IConsoleVariable* const CVarClothPhysics = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ClothPhysics"));
		return !CVarClothPhysics || CVarClothPhysics->GetBool();
	}
}

void FChaosDeformableComponentEndTickFunction::ExecuteTick(float DeltaTime, enum ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	QUICK_SCOPE_CYCLE_COUNTER(FChaosDeformableComponentEndTickFunction_ExecuteTick);
	if (Target)
	{
		Target->HandleExistingParallelSimulation();
	}
}

FString FChaosDeformableComponentEndTickFunction::DiagnosticMessage()
{
	if (Target)
	{
		return Target->GetFullName() + TEXT("[SimulationEndTick]");
	}
	return TEXT("<NULL>[SimulationEndTick]");
}

FName FChaosDeformableComponentEndTickFunction::DiagnosticContext(bool bDetailed)
{
	return FName("ChaosDeformableComponentEndTick");
}

UChaosDeformableComponentBase::UChaosDeformableComponentBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, bUseAttachedParentAsPoseComponent(1)  // By default use the parent component as leader pose component
	, bWaitForParallelTask(0)
	, bEnableSimulation(1)
	, bSuspendSimulation(0)
	, bBindToLeaderComponent(0)
	, bTeleport(0)
	, bReset(1)
	, bCollideWithEnvironment(0)
#if WITH_EDITORONLY_DATA
	, bSimulateInEditor(0)
#endif
	, TeleportDistanceThreshold(300.f)
	, TeleportRotationThreshold(0.f)
	, TeleportDistThresholdSquared(UE::ClothingSimulation::TeleportHelpers::ComputeTeleportDistanceThresholdSquared(TeleportDistanceThreshold))
	, TeleportCosineThresholdInRad(UE::ClothingSimulation::TeleportHelpers::ComputeTeleportCosineRotationThreshold(TeleportRotationThreshold))
	, TeleportMode(EClothingTeleportMode::None)
	, CollisionSources(MakeUnique<UE::Chaos::Deformable::FCollisionSources>(this, (bool)bCollideWithEnvironment))
{
	PrimaryComponentTick.EndTickGroup = TG_PostPhysics;

	// End tick runs after every other tick group to wait on the parallel simulation task without pumping the EOF queue.
	EndTickFunction.TickGroup = TG_LastDemotable;
	EndTickFunction.EndTickGroup = TG_LastDemotable;
	EndTickFunction.bCanEverTick = true;
	EndTickFunction.bStartWithTickEnabled = true;

	PrevRootBoneMatrix = GetBoneMatrix(0);
}

UChaosDeformableComponentBase::UChaosDeformableComponentBase(FVTableHelper& Helper)
	: Super(Helper)
{
}

UChaosDeformableComponentBase::~UChaosDeformableComponentBase() = default;

float UChaosDeformableComponentBase::GetTeleportDistanceThreshold() const
{
	return TeleportDistanceThreshold;
}

void UChaosDeformableComponentBase::SetTeleportDistanceThreshold(float Threshold)
{
	TeleportDistanceThreshold = Threshold;
	TeleportDistThresholdSquared = UE::ClothingSimulation::TeleportHelpers::ComputeTeleportDistanceThresholdSquared(TeleportDistanceThreshold);
}

float UChaosDeformableComponentBase::GetTeleportRotationThreshold() const
{
	return TeleportRotationThreshold;
}

void UChaosDeformableComponentBase::SetTeleportRotationThreshold(float Threshold)
{
	TeleportRotationThreshold = Threshold;
	TeleportCosineThresholdInRad = UE::ClothingSimulation::TeleportHelpers::ComputeTeleportCosineRotationThreshold(TeleportRotationThreshold);
}

void UChaosDeformableComponentBase::AddCollisionSource(USkinnedMeshComponent* SourceComponent, const UPhysicsAsset* SourcePhysicsAsset, bool bUseSphylsOnly)
{
	CollisionSources->Add(SourceComponent, SourcePhysicsAsset, bUseSphylsOnly);
}

void UChaosDeformableComponentBase::RemoveCollisionSource(const USkinnedMeshComponent* SourceComponent, const UPhysicsAsset* SourcePhysicsAsset)
{
	CollisionSources->Remove(SourceComponent, SourcePhysicsAsset);
}

void UChaosDeformableComponentBase::RemoveCollisionSources(const USkinnedMeshComponent* SourceComponent)
{
	CollisionSources->Remove(SourceComponent);
}

void UChaosDeformableComponentBase::ResetCollisionSources()
{
	CollisionSources->Reset();
}

void UChaosDeformableComponentBase::SetCollideWithEnvironment(bool bCollide)
{
	bCollideWithEnvironment = bCollide;
	CollisionSources->SetCollideWithEnvironment(bCollideWithEnvironment);
}

void UChaosDeformableComponentBase::SetSimulateInEditor(const bool bInSimulateInEditor)
{
#if WITH_EDITORONLY_DATA
	bSimulateInEditor = bInSimulateInEditor;
	// Editor-only tick gate must follow bSimulateInEditor so the simulation actually runs when toggled on.
	bTickInEditor = bInSimulateInEditor;
#endif
}

void UChaosDeformableComponentBase::InitializeSimulationSettings()
{
	CollisionSources->SetCollideWithEnvironment(bCollideWithEnvironment);
	TeleportDistThresholdSquared = UE::ClothingSimulation::TeleportHelpers::ComputeTeleportDistanceThresholdSquared(TeleportDistanceThreshold);
	TeleportCosineThresholdInRad = UE::ClothingSimulation::TeleportHelpers::ComputeTeleportCosineRotationThreshold(TeleportRotationThreshold);
}

bool UChaosDeformableComponentBase::IsSimulationSuspended() const
{
	return bSuspendSimulation || !IsSimulationEnabled();
}

bool UChaosDeformableComponentBase::IsSimulationEnabled() const
{
	return bEnableSimulation && GetSimulationProxy() && UE::Chaos::Deformable::Private::IsClothPhysicsEnabled();
}

void UChaosDeformableComponentBase::RecreateSimulationProxy()
{
	if (IsRegistered())
	{
		ResetSimulationProxy();

		const UChaosDeformableAssetBase* const Asset = GetDeformableAsset();
		if (!Asset && GetSkinnedAsset())
		{
			UE_LOGF(LogChaosDeformableComponent, Warning, "Chaos Deformable Component [%ls]: Skinned asset [%ls] isn't an asset this component can simulate.", *GetName(), *GetSkinnedAsset()->GetName());
		}
		else if (Asset && Asset->HasValidSimulationModels())
		{
			if (UE::Chaos::Deformable::Private::IsClothPhysicsEnabled())
			{
				// Note: CreateSimulationProxy and the proxy PostConstructor are both virtual.
				CreateSimulationProxy();
				if (UE::Chaos::Deformable::FDeformableSimulationProxyBase* const Proxy = GetSimulationProxy())
				{
					Proxy->PostConstructor();
				}
			}
		}
	}
	else
	{
		UE_LOGF(LogChaosDeformableComponent, Warning, "Chaos Deformable Component [%ls]: Trying to recreate the simulation proxy without being registered.", *GetName());
	}
}

void UChaosDeformableComponentBase::BuildSimulationProxy()
{
	RecreateSimulationProxy();
}

void UChaosDeformableComponentBase::OnRegister()
{
	LLM_SCOPE(ELLMTag::Chaos);

	// Register the component first, otherwise filling the properties and recreating the proxy wouldn't work
	Super::OnRegister();

	// Update the component bone transforms (for colliders) from the asset until these are animated from a leader component
	UpdateComponentSpaceTransforms();

	// Fill up the property collections with the original asset properties
	InitializeSimulationProperties();

	// Create the proxy to start the simulation
	RecreateSimulationProxy();

	// Update render visibility, so that an empty LODs doesn't unnecessarily go to render
	UpdateVisibility();

	// Update the collision sources and teleport thresholds
	InitializeSimulationSettings();

	// Register the dataflow simulation interface
	UE::Dataflow::RegisterSimulationInterface(this);

	// Register the TG_LastDemotable wait tick
	UpdateEndTickRegistration();
}

void UChaosDeformableComponentBase::OnUnregister()
{
	RegisterEndTick(false);

	Super::OnUnregister();

	// Release the simulation, then its runtime properties and interactors
	ResetSimulationProxy();
	ReleaseSimulationProperties();

	// Unregister the dataflow simulation interface
	UE::Dataflow::UnregisterSimulationInterface(this);
}

void UChaosDeformableComponentBase::WaitForExistingParallelSimulation_GameThread()
{
	check(IsInGameThread());
	HandleExistingParallelSimulation();
}

int32 UChaosDeformableComponentBase::FindSimulationModelIndex(int32 ModelIndex, FName ModelName, int32 NumSimulationProperties) const
{
	const UChaosDeformableAssetBase* const Asset = GetDeformableAsset();
	if (ModelName != NAME_None && Asset && Asset->GetNumSimulationModels() == NumSimulationProperties)
	{
		for (int32 Index = 0; Index < NumSimulationProperties; ++Index)
		{
			if (Asset->GetSimulationModelName(Index) == ModelName)
			{
				return Index;
			}
		}
	}
	return ModelIndex;
}

void UChaosDeformableComponentBase::SetComponentTickEnabled(bool bEnabled)
{
	Super::SetComponentTickEnabled(bEnabled);

	// Unregister the end tick when the component's tick is being disabled (it will be re-enabled on the next TickComponent / OnRegister once the component ticks again).
	if (!bEnabled)
	{
		RegisterEndTick(false);
	}
}

bool UChaosDeformableComponentBase::IsComponentTickEnabled() const
{
	bool bLeaderComponentTickEnabled = false;
	if (bBindToLeaderComponent)
	{
		// The leader is only kept when it's of the same family, see OnAttachmentChanged
		if (const UChaosDeformableComponentBase* const LeaderComponent = GetLeaderSimulationComponent())
		{
			bLeaderComponentTickEnabled = LeaderComponent->IsComponentTickEnabled();
		}
	}
	return (bEnableSimulation || bLeaderComponentTickEnabled) && Super::IsComponentTickEnabled();
}

void UChaosDeformableComponentBase::TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(Physics);
	QUICK_SCOPE_CYCLE_COUNTER(STAT_ChaosDeformableComponentTick);

	// Re-evaluate the end-tick registration so p.ClothPhysics.WaitForParallelClothTask and p.ClothPhysics.UseEndTickWait toggles take effect at runtime (no-op when state matches).
	UpdateEndTickRegistration();

	// Tick USkinnedMeshComponent first so it will update the predicted lod
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// Make sure that the previous frame simulation has completed
	HandleExistingParallelSimulation();

	if (IsSimulationEnabled())
	{
		UpdateTeleport();
	}

	if (!SimulationAsset.DataflowAsset)
	{
		// Update the proxy and start the simulation parallel task
		StartNewParallelSimulation(DeltaTime);

		// Wait in tick function for the simulation results if required
		if (ShouldWaitForParallelSimulationInTickComponent())
		{
			HandleExistingParallelSimulation();
		}
	}

#if WITH_EDITOR
	if (TickType == LEVELTICK_ViewportsOnly && bTickOnceInEditor && !bSimulateInEditor)
	{
		// Only tick once in editor when requested. This is used to update from caches by the Chaos Cache Manager.
		bTickInEditor = false;
		bTickOnceInEditor = false;
	}
#endif
	bResetRestLengthsFromMorphTarget = false;
}

bool UChaosDeformableComponentBase::RequiresPreEndOfFrameSync() const
{
	if (!ShouldUseEndTickWait() && !IsSimulationSuspended() && !ShouldWaitForParallelSimulationInTickComponent())
	{
		return true;
	}
	if (bBindToLeaderComponent)
	{
		if (UChaosDeformableComponentBase* const LeaderComponent = GetLeaderSimulationComponent())
		{
			return LeaderComponent->RequiresPreEndOfFrameSync();
		}
	}
	return Super::RequiresPreEndOfFrameSync();
}

void UChaosDeformableComponentBase::OnPreEndOfFrameSync()
{
	Super::OnPreEndOfFrameSync();

	if (!ShouldUseEndTickWait())
	{
		HandleExistingParallelSimulation();
	}
}

bool UChaosDeformableComponentBase::ShouldUseEndTickWait() const
{
	// Defaults to true (the CVar default) when the CVar can't be located
	static IConsoleVariable* const CVarClothPhysicsUseEndTickWait = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ClothPhysics.UseEndTickWait"));
	return !CVarClothPhysicsUseEndTickWait || CVarClothPhysicsUseEndTickWait->GetBool();
}

void UChaosDeformableComponentBase::UpdateEndTickRegistration()
{
	// Register the TG_LastDemotable wait tick when neither the in-tick wait nor the EOF-sync fallback is active.
	RegisterEndTick(ShouldUseEndTickWait() && !IsSimulationSuspended() && !ShouldWaitForParallelSimulationInTickComponent());
}

void UChaosDeformableComponentBase::RegisterEndTick(bool bRegister)
{
	if (bRegister != EndTickFunction.IsTickFunctionRegistered())
	{
		if (bRegister)
		{
			if (SetupActorComponentTickFunction(&EndTickFunction))
			{
				EndTickFunction.Target = this;
				// The simulation is dispatched from TickComponent, so PrimaryComponentTick is the correct prerequisite. USkeletalMeshComponent has a separate ClothTickFunction and pairs its end tick with that one.
				EndTickFunction.AddPrerequisite(this, PrimaryComponentTick);
			}
		}
		else
		{
			EndTickFunction.UnRegisterTickFunction();
		}
	}
}

FBoxSphereBounds UChaosDeformableComponentBase::CalcBounds(const FTransform& LocalToWorld) const
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_CalcChaosDeformableComponentBounds);

	FBoxSphereBounds NewBounds(ForceInitToZero);

	// Use cached local bounds if possible
	if (bCachedWorldSpaceBoundsUpToDate || bCachedLocalBoundsUpToDate)
	{
		NewBounds = bCachedLocalBoundsUpToDate ?
			CachedWorldOrLocalSpaceBounds.TransformBy(LocalToWorld) :
			CachedWorldOrLocalSpaceBounds.TransformBy(CachedWorldToLocalTransform * LocalToWorld.ToMatrixWithScale());

		if (bIncludeComponentLocationIntoBounds)
		{
			NewBounds = NewBounds + FBoxSphereBounds(LocalToWorld.GetLocation(), FVector(1.0f), 1.0f);
		}
	}
	else  // Calculate new bounds
	{
		FVector RootBoneOffset(ForceInitToZero);

		// If attached to a skeletal mesh component that uses fixed bounds, add the root bone translation
		if (const USkeletalMeshComponent* const SkeletalMeshComponent = Cast<USkeletalMeshComponent>(LeaderPoseComponent.Get()))
		{
			if (SkeletalMeshComponent->GetSkinnedAsset() && SkeletalMeshComponent->bComponentUseFixedSkelBounds)
			{
				RootBoneOffset = SkeletalMeshComponent->RootBoneTranslation; // Adjust bounds by root bone translation
			}
		}

		static IConsoleVariable* const CVarCacheLocalSpaceBounds = IConsoleManager::Get().FindConsoleVariable(TEXT("a.CacheLocalSpaceBounds"));
		const bool bCacheLocalSpaceBounds = CVarCacheLocalSpaceBounds ? (CVarCacheLocalSpaceBounds->GetInt() != 0) : true;

		const FTransform CachedBoundsTransform = bCacheLocalSpaceBounds ? FTransform::Identity : LocalToWorld;

		// Add render mesh bounds
		constexpr bool bHasValidBodies = false;
		NewBounds = CalcMeshBound((FVector3f)RootBoneOffset, bHasValidBodies, CachedBoundsTransform);

		if (bIncludeComponentLocationIntoBounds)
		{
			const FVector ComponentLocation = LocalToWorld.GetLocation();
			const FBoxSphereBounds ComponentLocationBounds(ComponentLocation, FVector(1.), 1.);
			if (bCacheLocalSpaceBounds)
			{
				NewBounds = NewBounds.TransformBy(LocalToWorld);
				NewBounds = NewBounds + ComponentLocationBounds;
				NewBounds = NewBounds.TransformBy(LocalToWorld.ToInverseMatrixWithScale());
			}
			else
			{
				NewBounds = NewBounds + ComponentLocationBounds;
			}
		}

		// Add sim mesh bounds
		FBoxSphereBounds SimulationBounds(ForceInit);
		if (IsSimulationEnabled())
		{
			SimulationBounds = GetSimulationProxy()->CalculateBounds_AnyThread();
		}
		else if (bBindToLeaderComponent)
		{
			if (const UChaosDeformableComponentBase* const LeaderComponent = GetLeaderSimulationComponent())
			{
				if (LeaderComponent->IsSimulationEnabled())
				{
					const UE::Chaos::Deformable::FDeformableSimulationProxyBase* const LeaderProxy = LeaderComponent->GetSimulationProxy();
					check(LeaderProxy); // valid pointer is included in IsSimulationEnabled
					SimulationBounds = LeaderProxy->CalculateBounds_AnyThread();
				}
			}
		}
		if (SimulationBounds.SphereRadius > UE_SMALL_NUMBER && FMath::IsFinite(SimulationBounds.Origin.X) && FMath::IsFinite(SimulationBounds.Origin.Y) && FMath::IsFinite(SimulationBounds.Origin.Z) &&
			FMath::IsFinite(SimulationBounds.BoxExtent.X) && FMath::IsFinite(SimulationBounds.BoxExtent.Y) && FMath::IsFinite(SimulationBounds.BoxExtent.Z) &&
			FMath::IsFinite(SimulationBounds.SphereRadius))  // Don't add the simulation bounds if there are empty, otherwise it could unwillingly add the component's location
		{
			NewBounds = NewBounds + SimulationBounds.TransformBy(CachedBoundsTransform);
		}

		CachedWorldOrLocalSpaceBounds = NewBounds;
		bCachedLocalBoundsUpToDate = bCacheLocalSpaceBounds;
		bCachedWorldSpaceBoundsUpToDate = !bCacheLocalSpaceBounds;

		if (bCacheLocalSpaceBounds)
		{
			CachedWorldToLocalTransform.SetIdentity();
			NewBounds = NewBounds.TransformBy(LocalToWorld);
		}
		else
		{
			CachedWorldToLocalTransform = LocalToWorld.ToInverseMatrixWithScale();
		}
	}
	return NewBounds;
}

void UChaosDeformableComponentBase::OnAttachmentChanged()
{
	if (bUseAttachedParentAsPoseComponent)
	{
		USkinnedMeshComponent* const AttachParentComponent = Cast<USkinnedMeshComponent>(GetAttachParent());
		UChaosDeformableComponentBase* const AttachSimulationComponent = Cast<UChaosDeformableComponentBase>(AttachParentComponent);
		// Cleared on an incompatible parent so a re-attached follower stops using its previous leader's simulation
		LeaderSimulationComponent = AttachSimulationComponent && IsCompatibleLeader(*AttachSimulationComponent) ? AttachSimulationComponent : nullptr;

		SetLeaderPoseComponent(AttachParentComponent);  // If the cast fail, remove the current leader

		// When parented to a skeletal mesh, the anim setup needs re-initializing in order to use the follower's bones requirement
		if (USkeletalMeshComponent* const SkeletalMeshComponent = Cast<USkeletalMeshComponent>(AttachParentComponent))
		{
			SkeletalMeshComponent->RecalcRequiredBones(SkeletalMeshComponent->GetPredictedLODLevel());
		}
	}

	Super::OnAttachmentChanged();
}

bool UChaosDeformableComponentBase::IsVisible() const
{
	return bHasValidRenderDataForVisibility && Super::IsVisible();
}

void UChaosDeformableComponentBase::CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	const UChaosDeformableAssetBase* const Asset = GetDeformableAsset();
	if (!Asset || !Asset->GetResourceForRendering())
	{
		return;
	}

	const int32 EntryCountBefore = OutParams.Num();
	Super::CollectPSOPrecacheData(BasePrecachePSOParams, OutParams);

	// The simulation rewrites the rendered position buffer every frame, independent of material WPO.
	// Force RT dynamic-geometry update on entries we just appended so ray-tracing PSO variants are precached.
	for (int32 Index = EntryCountBefore; Index < OutParams.Num(); ++Index)
	{
		OutParams[Index].PSOPrecacheParams.bRequireRTDynamicGeometryUpdate = true;
	}
}

void UChaosDeformableComponentBase::RefreshBoneTransforms(FActorComponentTickFunction* /*TickFunction*/)
{
	MarkRenderDynamicDataDirty();

	bNeedToFlipSpaceBaseBuffers = true;
	bHasValidBoneTransform = false;
	FlipEditableSpaceBases();
	bHasValidBoneTransform = true;
}

void UChaosDeformableComponentBase::GetUpdateClothSimulationData_AnyThread(TMap<int32, FClothSimulData>& OutClothSimulData, FMatrix& OutLocalToWorld, float& OutBlendWeight) const
{
	OutLocalToWorld = GetComponentToWorld().ToMatrixWithScale();

	const UChaosDeformableComponentBase* const LeaderComponent = GetLeaderSimulationComponent();
	const UE::Chaos::Deformable::FDeformableSimulationProxyBase* const LeaderProxy = LeaderComponent ? LeaderComponent->GetSimulationProxy() : nullptr;
	const UE::Chaos::Deformable::FDeformableSimulationProxyBase* const Proxy = GetSimulationProxy();
	if (LeaderProxy && bBindToLeaderComponent)
	{
		OutBlendWeight = BlendWeight;
		OutClothSimulData = LeaderProxy->GetCurrentSimulationData_AnyThread();
	}
	else if (IsSimulationEnabled() && !bBindToLeaderComponent && Proxy)
	{
		OutBlendWeight = BlendWeight;
		OutClothSimulData = Proxy->GetCurrentSimulationData_AnyThread();
	}
	else
	{
		OutClothSimulData.Reset();
	}

	// Blend the simulation out whenever the simulation data is invalid
	if (!OutClothSimulData.Num())
	{
		OutBlendWeight = 0.0f;
	}
}

void UChaosDeformableComponentBase::GetAdditionalRequiredBonesForLeader(int32 LeaderLODIndex, TArray<FBoneIndexType>& InOutRequiredBones) const
{
	TArray<FBoneIndexType> RequiredBones;

	// Add the follower's bones (including sim and render mesh bones, both stored in the LODRenderData RequiredBones array)
	if (const FSkeletalMeshRenderData* const SkeletalMeshRenderData = GetSkeletalMeshRenderData())
	{
		const int32 MinLODIndex = ComputeMinLOD();
		const int32 MaxLODIndex = FMath::Max(GetNumLODs() - 1, MinLODIndex);

		const int32 LODIndex = FMath::Clamp(LeaderLODIndex, MinLODIndex, MaxLODIndex);

		if (SkeletalMeshRenderData->LODRenderData.IsValidIndex(LODIndex))
		{
			RequiredBones.Reserve(SkeletalMeshRenderData->LODRenderData[LODIndex].RequiredBones.Num());

			for (const FBoneIndexType RequiredBone : SkeletalMeshRenderData->LODRenderData[LODIndex].RequiredBones)
			{
				if (GetLeaderBoneMap().IsValidIndex(RequiredBone))
				{
					const int32 FollowerRequiredLeaderBone = GetLeaderBoneMap()[RequiredBone];
					if (FollowerRequiredLeaderBone != INDEX_NONE)
					{
						RequiredBones.Add((FBoneIndexType)FollowerRequiredLeaderBone);
					}
				}
			}

			// Then sort array of required bones in hierarchy order
			RequiredBones.Sort();
		}
	}

	// Merge the physics asset bones (the leader's physics asset can be different to this component's asset)
	if (const UChaosDeformableAssetBase* const Asset = GetDeformableAsset())
	{
		for (int32 ModelIndex = 0; ModelIndex < Asset->GetNumSimulationModels(); ++ModelIndex)
		{
			if (const UPhysicsAsset* const PhysicsAsset = Asset->GetPhysicsAssetForModel(ModelIndex))
			{
				if (const USkinnedAsset* const LeaderSkinnedAsset = ensure(LeaderPoseComponent.IsValid()) ? LeaderPoseComponent->GetSkinnedAsset() : nullptr)  // Needs the leader SkinnedAsset for the correct RefSkeleton
				{
					USkinnedMeshComponent::GetPhysicsRequiredBones(LeaderSkinnedAsset, PhysicsAsset, RequiredBones);
				}
			}
		}
	}

	if (RequiredBones.Num())
	{
		// Make sure all of these are in RequiredBones, note MergeInBoneIndexArrays requires the arrays to be sorted and bone must be unique
		MergeInBoneIndexArrays(InOutRequiredBones, RequiredBones);
	}
}

void UChaosDeformableComponentBase::FinalizeBoneTransform()
{
	Super::FinalizeBoneTransform();

	OnBoneTransformsFinalizedMC.Broadcast();
}

FDelegateHandle UChaosDeformableComponentBase::RegisterOnBoneTransformsFinalizedDelegate(const FOnBoneTransformsFinalizedMultiCast::FDelegate& Delegate)
{
	return OnBoneTransformsFinalizedMC.Add(Delegate);
}

void UChaosDeformableComponentBase::UnregisterOnBoneTransformsFinalizedDelegate(const FDelegateHandle& DelegateHandle)
{
	OnBoneTransformsFinalizedMC.Remove(DelegateHandle);
}

FPrimitiveSceneProxy* UChaosDeformableComponentBase::CreateSceneProxy()
{
	if (CheckPSOPrecachingAndBoostPriority() && GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached)
	{
		return nullptr;  // Delay the proxy while its PSOs are still compiling
	}
	FPrimitiveSceneProxy* SceneProxyResult = nullptr;
	// Use a proxy that skips the draw of a simulation-only LOD (no render vertices).
	// No Nanite branch, the simulation render data never builds Nanite resources.
	FSkeletalMeshRenderData* const SkeletalMeshRenderData = GetSkeletalMeshRenderData();
	if (SkeletalMeshRenderData &&
		SkeletalMeshRenderData->LODRenderData.IsValidIndex(GetPredictedLODLevel()) &&
		!bHideSkin &&
		MeshObject)
	{
		SceneProxyResult = ::new UE::Chaos::Deformable::FDeformableSkeletalMeshSceneProxy(this, SkeletalMeshRenderData);
	}
#if UE_ENABLE_DEBUG_DRAWING
	SendRenderDebugPhysics(SceneProxyResult);  // Kept for parity with the base path, no effect on the simulation debug rendering
#endif
	return SceneProxyResult;
}

void UChaosDeformableComponentBase::HandleExistingParallelSimulation()
{
	if (bBindToLeaderComponent)
	{
		if (UChaosDeformableComponentBase* const LeaderComponent = GetLeaderSimulationComponent())
		{
			LeaderComponent->HandleExistingParallelSimulation();
		}
	}

	UE::Chaos::Deformable::FDeformableSimulationProxyBase* const Proxy = GetSimulationProxy();
	if (Proxy && Proxy->IsParallelSimulationTaskValid())
	{
		Proxy->CompleteParallelSimulation_GameThread();
		InvalidateCachedBounds();
	}
}

bool UChaosDeformableComponentBase::ShouldWaitForParallelSimulationInTickComponent() const
{
	static IConsoleVariable* const CVarClothPhysicsWaitForParallelClothTask = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ClothPhysics.WaitForParallelClothTask"));

	return bWaitForParallelTask || (CVarClothPhysicsWaitForParallelClothTask && CVarClothPhysicsWaitForParallelClothTask->GetBool());
}

void UChaosDeformableComponentBase::UpdateTeleport()
{
	const FMatrix CurRootBoneMat = GetBoneMatrix(0);
	TeleportMode = (bTeleport || bTeleportOnce) ? ((bReset || bResetOnce) ? EClothingTeleportMode::TeleportAndReset : EClothingTeleportMode::Teleport) : EClothingTeleportMode::None;
	TeleportMode = UE::ClothingSimulation::TeleportHelpers::CalculateClothingTeleport(TeleportMode, CurRootBoneMat, PrevRootBoneMatrix, (bReset || bResetOnce), TeleportDistThresholdSquared, TeleportCosineThresholdInRad);
	PrevRootBoneMatrix = CurRootBoneMat;
	bTeleportOnce = false;
	bResetOnce = false;
}

void UChaosDeformableComponentBase::UpdateComponentSpaceTransforms()
{
	check(IsRegistered());

	const UChaosDeformableAssetBase* const Asset = GetDeformableAsset();
	if (!LeaderPoseComponent.IsValid() && Asset)
	{
		FSkeletalMeshRenderData* const RenderData = Asset->GetResourceForRendering();
		const int32 LODIndex = GetPredictedLODLevel();
		if (RenderData && RenderData->LODRenderData.IsValidIndex(LODIndex))
		{
			FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
			Asset->FillComponentSpaceTransforms(Asset->GetRefSkeleton().GetRefBonePose(), LODData.RequiredBones, GetEditableComponentSpaceTransforms());

			bNeedToFlipSpaceBaseBuffers = true;  // Have updated space bases so need to flip
			FlipEditableSpaceBases();
			bHasValidBoneTransform = true;
		}
	}
}

void UChaosDeformableComponentBase::UpdateVisibility()
{
	const UChaosDeformableAssetBase* const Asset = GetDeformableAsset();
	const FSkeletalMeshRenderData* const SkeletalMeshRenderData = Asset ? Asset->GetResourceForRendering() : nullptr;
	bHasValidRenderDataForVisibility = SkeletalMeshRenderData && SkeletalMeshRenderData->GetFirstValidLODIdx(0) != INDEX_NONE;

	// Dirties the render state, otherwise a mesh set after registration never gets a mesh object (e.g. thumbnail scenes)
	SetVisibility(bHasValidRenderDataForVisibility);
}

#if WITH_EDITOR
void UChaosDeformableComponentBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (const FProperty* const Property = PropertyChangedEvent.Property)
	{
		if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UChaosDeformableComponentBase, bSimulateInEditor))
		{
			SetSimulateInEditor(bSimulateInEditor);  // Do not remove, ImportText_Direct skips the UPROPERTY Setter
		}
		if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UChaosDeformableComponentBase, bCollideWithEnvironment))
		{
			CollisionSources->SetCollideWithEnvironment(bCollideWithEnvironment);
		}
		if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UChaosDeformableComponentBase, TeleportDistanceThreshold))
		{
			TeleportDistThresholdSquared = UE::ClothingSimulation::TeleportHelpers::ComputeTeleportDistanceThresholdSquared(TeleportDistanceThreshold);
		}
		if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UChaosDeformableComponentBase, TeleportRotationThreshold))
		{
			TeleportCosineThresholdInRad = UE::ClothingSimulation::TeleportHelpers::ComputeTeleportCosineRotationThreshold(TeleportRotationThreshold);
		}
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

bool UChaosDeformableComponentBase::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UChaosDeformableComponentBase, SimulationAsset))
	{
		static IConsoleVariable* const CVarEnableSimulationDataflow = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Dataflow.EnableSimulation"));
		return CVarEnableSimulationDataflow && CVarEnableSimulationDataflow->GetBool();
	}

	return true;
}
#endif // WITH_EDITOR
