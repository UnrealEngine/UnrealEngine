// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindSubsystem.h"
#include "Animation/Skeleton.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "DynamicWindData.h"
#include "DynamicWindProvider.h"
#include "DynamicWindSkeletalData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "GlobalRenderResources.h"
#include "Math/GenericOctree.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "DynamicWindStats.h"
#include "ScenePrivate.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

FORCEINLINE uint32 GetTypeHash(const FPrimitiveInstanceId& Id)
{
	return ::GetTypeHash(Id.GetAsIndex());
}

namespace
{
	TAutoConsoleVariable<bool> CVarDynamicWindEnable(
		TEXT("DynamicWind.Enable"),
		true,
		TEXT("Whether or not to enable the dynamic wind subsystem"),
		ECVF_RenderThreadSafe | ECVF_ReadOnly
	);

	TAutoConsoleVariable<float> CVarDynamicWindTrackGracePeriod(
		TEXT("DynamicWind.TrackGracePeriod"),
		3.0f,
		TEXT("Seconds an instance's track is retained after the last force exits, so a ")
		TEXT("returning force can re-arm without reallocating. 0 = immediate reclaim."),
		ECVF_Default
	);

	TAutoConsoleVariable<bool> CVarDynamicWindEnableForceSimulation(
		TEXT("DynamicWind.Force.Enable"),
		true,
		TEXT("Whether to register the dynamic wind subsystem's component delegates and run ")
		TEXT("the force / push-capsule simulation pipeline. When false, foliage still gets ")
		TEXT("cardinal wind via the base provider but no per-instance force response. Read-only ")
		TEXT("because the delegates are bound at subsystem PostInitialize and not torn down later."),
		ECVF_ReadOnly
	);

	/** Slack added to a force's radius when querying for overlap, to absorb minor numerical jitter. */
	constexpr float InstanceCoverageMarginCm = 50.0f;
}

//
// Per-component instance octree
//

namespace
{
	struct FInstanceOctreeElement
	{
		FPrimitiveInstanceId   InstanceId = FPrimitiveInstanceId();
		FBoxSphereBounds       Bounds     = FBoxSphereBounds(ForceInit);
	};

	struct FInstanceOctreeSemantics
	{
		enum { MaxElementsPerLeaf = 16 };
		enum { MinInclusiveElementsPerNode = 7 };
		enum { MaxNodeDepth = 12 };

		typedef TInlineAllocator<MaxElementsPerLeaf> ElementAllocator;

		FORCEINLINE static FBoxCenterAndExtent GetBoundingBox(const FInstanceOctreeElement& E)
		{
			return FBoxCenterAndExtent(E.Bounds.Origin, FVector(E.Bounds.BoxExtent));
		}

		FORCEINLINE static bool AreElementsEqual(const FInstanceOctreeElement& A, const FInstanceOctreeElement& B)
		{
			return A.InstanceId == B.InstanceId;
		}

		FORCEINLINE static void SetElementId(const FInstanceOctreeElement& /*Element*/, FOctreeElementId2 /*Id*/)
		{
		}
	};
}

struct FInstanceOctree
{
	using FOctreeImpl = TOctree2<FInstanceOctreeElement, FInstanceOctreeSemantics>;
	FOctreeImpl Octree;

	explicit FInstanceOctree(const FBoxSphereBounds& Bounds)
		: Octree(Bounds.Origin, FMath::Max(Bounds.BoxExtent.GetMax(), 100.0))
	{
	}
};

//
// Per-component subsystem state
//

struct UDynamicWindSubsystem::FComponentState
{
	TWeakObjectPtr<UInstancedSkinnedMeshComponent> Component;

	// Element id back-reference filled by FComponentOctreeSemantics::SetElementId.
	FOctreeElementId2 OctreeId;

	// Coverage sources currently overlapping this component (force or push capsule).
	TSet<FCoverageSourceId> CoveringSources;

	// Per-instance lifecycle.
	//   TrackIndex                                  = INDEX_NONE  -> not allocated
	//   CoveringSources.IsEmpty() && DecayDeadline >  0 -> decaying, will reclaim at deadline
	//   CoveringSources.IsEmpty() && DecayDeadline <= 0 -> ready for immediate reclaim
	struct FInstanceTrackInfo
	{
		int32                   TrackIndex    = INDEX_NONE;
		TSet<FCoverageSourceId> CoveringSources;
		double                  DecayDeadline = 0.0;
	};
	TMap<FPrimitiveInstanceId, FInstanceTrackInfo> Instances;

	// Lazy: built on first force coverage query, retained until component unregisters.
	TUniquePtr<FInstanceOctree> InstanceOctreePtr;
};

//
// Scene-wide component octree (OctreeId-on-element idiom)
//

namespace
{
	struct FComponentOctreeElement
	{
		UDynamicWindSubsystem::FComponentState* State = nullptr;
		FBoxSphereBounds Bounds = FBoxSphereBounds(ForceInit);
	};

	struct FComponentOctreeSemantics
	{
		enum { MaxElementsPerLeaf = 16 };
		enum { MinInclusiveElementsPerNode = 7 };
		enum { MaxNodeDepth = 12 };

		typedef TInlineAllocator<MaxElementsPerLeaf> ElementAllocator;

		FORCEINLINE static FBoxCenterAndExtent GetBoundingBox(const FComponentOctreeElement& E)
		{
			return FBoxCenterAndExtent(E.Bounds.Origin, E.Bounds.BoxExtent);
		}

		FORCEINLINE static bool AreElementsEqual(const FComponentOctreeElement& A, const FComponentOctreeElement& B)
		{
			return A.State == B.State;
		}

		FORCEINLINE static void SetElementId(const FComponentOctreeElement& Element, FOctreeElementId2 Id)
		{
			if (Element.State)
			{
				Element.State->OctreeId = Id;
			}
		}
	};
}

struct UDynamicWindSubsystem::FComponentOctree
{
	using FOctreeImpl = TOctree2<FComponentOctreeElement, FComponentOctreeSemantics>;
	FOctreeImpl Octree;

	FComponentOctree()
		: Octree(FVector::ZeroVector, 2097152.0)
	{
	}
};

//
// Subsystem lifecycle
//

bool UDynamicWindSubsystem::IsEnabled()
{
	return CVarDynamicWindEnable.GetValueOnAnyThread();
}

bool UDynamicWindSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return IsEnabled();
}

void UDynamicWindSubsystem::PostInitialize()
{
	Super::PostInitialize();


	if (UWorld* World = GetWorld())
	{
		CreateTransformProvider(*World);
	}

	// Component-side provider promotion (and the catch-up walk that promotes already-registered components). Only runs in worlds where
	// transient swaps cannot leak into saved data: Game (cooked / standalone) and PIE. The base wind path keeps working in
	// editor preview / inactive worlds via the static UDynamicWindData asset.
	const UWorld* World = GetWorld();
	const bool bShouldPromoteComponents = World
		&& (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE)
		&& CVarDynamicWindEnableForceSimulation.GetValueOnGameThread();

	if (bShouldPromoteComponents)
	{
		OnRegisteredHandle               = UInstancedSkinnedMeshComponent::OnRegistered.AddUObject(this, &UDynamicWindSubsystem::OnComponentRegistered);
		OnUnregisteredHandle             = UInstancedSkinnedMeshComponent::OnUnregistered.AddUObject(this, &UDynamicWindSubsystem::OnComponentUnregistered);
		OnTransformProviderChangedHandle = UInstancedSkinnedMeshComponent::OnTransformProviderChanged.AddUObject(this, &UDynamicWindSubsystem::OnComponentSetTransformProvider);

		for (TObjectIterator<UInstancedSkinnedMeshComponent> It; It; ++It)
		{
			// TObjectIterator is process-wide. Filter to this subsystem's world before any
			// side-effecting update so we don't disturb transforms/bounds on components
			// owned by editor preview worlds, other PIE clients/servers, or asset thumbnails.
			if (It->GetWorld() != World)
			{
				continue;
			}

			// Catch-up registration: component existed before our subsystem and we missed
			// its OnRegister-driven updates. UpdateComponentToWorld walks up the attachment
			// chain so children whose parent transform was set after their own OnRegister
			// get a fresh world transform; UpdateBounds recomputes Bounds against it.
			It->UpdateComponentToWorld();
			It->UpdateBounds();
			OnComponentRegistered(*It);
			OnComponentTransformChanged(*It);
		}
	}

	TrackDecayTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UDynamicWindSubsystem::TickTrackDecay),
		0.0f);

#if WITH_EDITOR
	OnPreRecreateScene = FWorldDelegates::OnPreRecreateScene.AddLambda(
		[this](UWorld* World)
		{
			if (World == GetWorld())
			{
				ReleaseTransformProvider();
			}
		}
	);
	OnPostRecreateScene = FWorldDelegates::OnPostRecreateScene.AddLambda(
		[this](UWorld* World)
		{
			if (World == GetWorld())
			{
				CreateTransformProvider(*World);
			}
		}
	);
#endif
}

void UDynamicWindSubsystem::PreDeinitialize()
{
	if (OnRegisteredHandle.IsValid())
	{
		UInstancedSkinnedMeshComponent::OnRegistered.Remove(OnRegisteredHandle);
		OnRegisteredHandle.Reset();
	}

	if (OnUnregisteredHandle.IsValid())
	{
		UInstancedSkinnedMeshComponent::OnUnregistered.Remove(OnUnregisteredHandle);
		OnUnregisteredHandle.Reset();
	}

	if (OnTransformProviderChangedHandle.IsValid())
	{
		UInstancedSkinnedMeshComponent::OnTransformProviderChanged.Remove(OnTransformProviderChangedHandle);
		OnTransformProviderChangedHandle.Reset();
	}

	if (TrackDecayTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TrackDecayTickerHandle);
		TrackDecayTickerHandle.Reset();
	}

	Forces.Reset();
	PushCapsules.Reset();
	Components.Reset();
	ComponentOctreePtr.Reset();
	DataInstanceToComponents.Reset();
	AssetToDataInstance.Reset();

	ReleaseTransformProvider();

#if WITH_EDITOR
	if (OnPreRecreateScene.IsValid())
	{
		FWorldDelegates::OnPreRecreateScene.Remove(OnPreRecreateScene);
		OnPreRecreateScene.Reset();
	}

	if (OnPostRecreateScene.IsValid())
	{
		FWorldDelegates::OnPostRecreateScene.Remove(OnPostRecreateScene);
		OnPostRecreateScene.Reset();
	}
#endif

	Super::PreDeinitialize();
}

void UDynamicWindSubsystem::EnsureComponentOctree()
{
	if (ComponentOctreePtr)
	{
		return;
	}

	ComponentOctreePtr = MakePimpl<FComponentOctree>();

	for (auto& [WeakComp, State] : Components)
	{
		if (!State)
		{
			continue;
		}

		UInstancedSkinnedMeshComponent* Comp = WeakComp.Get();
		if (!IsValid(Comp))
		{
			continue;
		}

		FComponentOctreeElement Element;
		Element.State  = State.Get();
		Element.Bounds = Comp->Bounds;
		ComponentOctreePtr->Octree.AddElement(Element);
	}
}

float UDynamicWindSubsystem::GetBlendedWindAmplitude() const
{
	if (TransformProvider.IsValid())
	{
		return TransformProvider->GetBlendedWindAmplitude();
	}

	return -1.0f;
}

void UDynamicWindSubsystem::UpdateWindParameters(const FDynamicWindParameters& Parameters)
{
	if (TransformProvider.IsValid())
	{
		ENQUEUE_RENDER_COMMAND(UpdateDynamicWindParameters)(
			[WindProvider = TransformProvider, WindParameters = Parameters](FRHICommandListImmediate&) mutable
			{
				WindProvider->UpdateParameters(WindParameters);
			}
		);
	}
}

//
// Component-state helpers
//

UDynamicWindSubsystem::FComponentState& UDynamicWindSubsystem::EnsureComponentState(UInstancedSkinnedMeshComponent* Component)
{
	const TWeakObjectPtr<UInstancedSkinnedMeshComponent> Key(Component);
	if (TPimplPtr<FComponentState>* Existing = Components.Find(Key))
	{
		return **Existing;
	}

	TPimplPtr<FComponentState> NewState = MakePimpl<FComponentState>();
	FComponentState& Ref = *NewState;
	Components.Add(Key, MoveTemp(NewState));
	return Ref;
}

UDynamicWindSubsystem::FComponentState* UDynamicWindSubsystem::FindComponentState(UInstancedSkinnedMeshComponent* Component)
{
	const TWeakObjectPtr<UInstancedSkinnedMeshComponent> Key(Component);
	if (TPimplPtr<FComponentState>* Existing = Components.Find(Key))
	{
		return Existing->Get();
	}
	return nullptr;
}

void UDynamicWindSubsystem::GatherComponentsOverlappingSphere(const FVector& Origin, float Radius,
	TArray<UInstancedSkinnedMeshComponent*>& OutComponents) const
{
	OutComponents.Reset();
	if (!ComponentOctreePtr.IsValid())
	{
		return;
	}

	const FBoxCenterAndExtent QueryBounds(Origin, FVector(Radius));
	const float RadiusSq = Radius * Radius;

	ComponentOctreePtr->Octree.FindElementsWithBoundsTest(QueryBounds,
		[&](const FComponentOctreeElement& Element)
		{
			if (!Element.State)
			{
				return;
			}
			UInstancedSkinnedMeshComponent* Comp = Element.State->Component.Get();
			if (!Comp)
			{
				return;
			}
			const float CombinedRadius = Radius + Element.Bounds.SphereRadius;
			if (FVector::DistSquared(Element.Bounds.Origin, Origin) <= CombinedRadius * CombinedRadius)
			{
				OutComponents.Add(Comp);
			}
		});
}

void UDynamicWindSubsystem::GatherComponentsOverlappingCapsule(const FVector& A, const FVector& B, float Radius,
	TArray<UInstancedSkinnedMeshComponent*>& OutComponents) const
{
	OutComponents.Reset();
	if (!ComponentOctreePtr.IsValid())
	{
		return;
	}

	// Query AABB: capsule's swept bounding box plus radius padding.
	const FBox CapsuleAABB = (FBox(A, A) + FBox(B, B)).ExpandBy(Radius);
	const FBoxCenterAndExtent QueryBounds(CapsuleAABB);

	ComponentOctreePtr->Octree.FindElementsWithBoundsTest(QueryBounds,
		[&](const FComponentOctreeElement& Element)
		{
			if (!Element.State)
			{
				return;
			}

			UInstancedSkinnedMeshComponent* Comp = Element.State->Component.Get();
			if (!Comp)
			{
				return;
			}

			// Capsule (segment+radius) vs sphere (component bounds): point-to-segment
			// distance, sphere-sphere overlap on the squared distance.
			const float DistSq = FMath::PointDistToSegmentSquared(Element.Bounds.Origin, A, B);
			const float CombinedRadius = Radius + Element.Bounds.SphereRadius;
			if (DistSq <= CombinedRadius * CombinedRadius)
			{
				OutComponents.Add(Comp);
			}
		});
}

void UDynamicWindSubsystem::EnsureInstanceOctreeBuilt(UInstancedSkinnedMeshComponent* Component, FComponentState& State)
{
	if (State.InstanceOctreePtr.IsValid() || !IsValid(Component))
	{
		return;
	}

	const USkinnedAsset* SkinnedAsset = Component->GetSkinnedAsset();
	const FBoxSphereBounds SkeletonBounds = SkinnedAsset
		? SkinnedAsset->GetBounds()
		: FBoxSphereBounds(FVector::ZeroVector, FVector(50.0), 50.0);

	State.InstanceOctreePtr = MakeUnique<FInstanceOctree>(Component->Bounds);

	const int32 InstanceCount = Component->GetInstanceCount();
	for (int32 InstanceIdx = 0; InstanceIdx < InstanceCount; ++InstanceIdx)
	{
		const FPrimitiveInstanceId InstanceId = Component->GetInstanceId(InstanceIdx);

		FTransform InstanceXfm;
		if (!Component->GetInstanceTransform(InstanceId, InstanceXfm, /*bWorldSpace=*/ true))
		{
			continue;
		}

		FInstanceOctreeElement Element;
		Element.InstanceId = InstanceId;
		Element.Bounds        = SkeletonBounds.TransformBy(InstanceXfm);
		State.InstanceOctreePtr->Octree.AddElement(Element);
	}
}

//
// DataInstance lifetime
//

UDynamicWindDataInstance* UDynamicWindSubsystem::GetOrCreateDataInstance(UDynamicWindData* ParentData, USkinnedAsset* SkinnedAsset)
{
	if (!IsValid(ParentData) || !IsValid(SkinnedAsset))
	{
		return nullptr;
	}

	const TWeakObjectPtr<USkinnedAsset> WeakAsset(SkinnedAsset);
	if (TObjectPtr<UDynamicWindDataInstance>* Existing = AssetToDataInstance.Find(WeakAsset))
	{
		if (IsValid(*Existing))
		{
			return *Existing;
		}
		AssetToDataInstance.Remove(WeakAsset);
	}

	UDynamicWindDataInstance* DataInstance = UDynamicWindDataInstance::CreateDynamicWindDataInstance(this, ParentData, SkinnedAsset);
	if (DataInstance)
	{
		AssetToDataInstance.Add(WeakAsset, DataInstance);
	}
	return DataInstance;
}

void UDynamicWindSubsystem::ReleaseDataInstanceIfEmpty(UDynamicWindDataInstance* DataInstance)
{
	if (!DataInstance)
	{
		return;
	}

	TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>>* ComponentSet = DataInstanceToComponents.Find(DataInstance);
	if (ComponentSet && !ComponentSet->IsEmpty())
	{
		return;
	}

	if (ComponentSet)
	{
		DataInstanceToComponents.Remove(DataInstance);
	}

	if (USkinnedAsset* Asset = DataInstance->GetSkinnedAsset())
	{
		AssetToDataInstance.Remove(TWeakObjectPtr<USkinnedAsset>(Asset));
	}
}

template <>
struct UDynamicWindSubsystem::TCoverageSourceTraits<FDynamicWindForceParameters>
{
	using FParameters = FDynamicWindForceParameters;
	using FHandle     = FDynamicWindForceHandle;

	static constexpr ECoverageSourceKind Kind = ECoverageSourceKind::Force;

	static TSparseArray<TCoverageSlot<FParameters>>& GetSources(UDynamicWindSubsystem& Subsystem)
	{
		return Subsystem.Forces;
	}

	static void GatherOverlappingComponents(const UDynamicWindSubsystem& Subsystem, const FParameters& Params, float Margin,
	                                        TArray<UInstancedSkinnedMeshComponent*>& Out)
	{
		Subsystem.GatherComponentsOverlappingSphere(Params.Origin, Params.Radius + Margin, Out);
	}

	static FBoxCenterAndExtent GetInstanceQueryBounds(const FParameters& Params, float Margin)
	{
		return FBoxCenterAndExtent(Params.Origin, FVector(Params.Radius + Margin));
	}

	static bool OverlapsInstance(const FParameters& Params, float Margin, const FBoxSphereBounds& InstanceBounds)
	{
		const float CombinedRadius = Params.Radius + Margin + InstanceBounds.SphereRadius;
		return FVector::DistSquared(InstanceBounds.Origin, Params.Origin) <= CombinedRadius * CombinedRadius;
	}

	static bool IsSpatialChange(const FParameters& A, const FParameters& B)
	{
		return !A.Origin.Equals(B.Origin, 1.0f) || !FMath::IsNearlyEqual(A.Radius, B.Radius, 1.0f);
	}
};

template <>
struct UDynamicWindSubsystem::TCoverageSourceTraits<FDynamicWindPushCapsuleParameters>
{
	using FParameters = FDynamicWindPushCapsuleParameters;
	using FHandle     = FDynamicWindPushCapsuleHandle;

	static constexpr ECoverageSourceKind Kind = ECoverageSourceKind::PushCapsule;

	static TSparseArray<TCoverageSlot<FParameters>>& GetSources(UDynamicWindSubsystem& Subsystem)
	{
		return Subsystem.PushCapsules;
	}

	static void GatherOverlappingComponents(const UDynamicWindSubsystem& Subsystem, const FParameters& Params, float Margin,
	                                        TArray<UInstancedSkinnedMeshComponent*>& Out)
	{
		Subsystem.GatherComponentsOverlappingCapsule(Params.A, Params.B, Params.Radius + Margin, Out);
	}

	static FBoxCenterAndExtent GetInstanceQueryBounds(const FParameters& Params, float Margin)
	{
		const FBox AABB = (FBox(Params.A, Params.A) + FBox(Params.B, Params.B)).ExpandBy(Params.Radius + Margin);
		return FBoxCenterAndExtent(AABB);
	}

	static bool OverlapsInstance(const FParameters& Params, float Margin, const FBoxSphereBounds& InstanceBounds)
	{
		const float DistSq = FMath::PointDistToSegmentSquared(InstanceBounds.Origin, Params.A, Params.B);
		const float CombinedRadius = Params.Radius + Margin + InstanceBounds.SphereRadius;
		return DistSq <= CombinedRadius * CombinedRadius;
	}

	static bool IsSpatialChange(const FParameters& A, const FParameters& B)
	{
		return !A.A.Equals(B.A, 1.0f) || !A.B.Equals(B.B, 1.0f) || !FMath::IsNearlyEqual(A.Radius, B.Radius, 1.0f);
	}
};

struct UDynamicWindSubsystem::FCoverageOps
{
	using FInstanceTrackInfo = FComponentState::FInstanceTrackInfo;

	/**
	 * Drop a single source from a single component: removes it from the component's
	 * covering set and from every instance's covering set, starts decay on instances
	 * whose covering sets just became empty.
	 */
	static void OnSourceExited(FCoverageSourceId Source, UInstancedSkinnedMeshComponent* Component, FComponentState& State)
	{
		if (!IsValid(Component))
		{
			return;
		}

		State.CoveringSources.Remove(Source);

		const float GracePeriod = FMath::Max(CVarDynamicWindTrackGracePeriod.GetValueOnAnyThread(), 0.0f);
		const double Now = FApp::GetCurrentTime();

		for (TPair<FPrimitiveInstanceId, FInstanceTrackInfo>& Pair : State.Instances)
		{
			FInstanceTrackInfo& Info = Pair.Value;
			if (Info.CoveringSources.Remove(Source) > 0 && Info.CoveringSources.IsEmpty())
			{
				Info.DecayDeadline = Now + GracePeriod;
			}
		}
	}

	/**
	 * Drop ALL sources from a component, dispatching per-kind cleanup. Used when a
	 * component unregisters: we can't iterate the per-kind sparse arrays generically,
	 * so we switch on Source.Kind to reach the matching slot's CoveredComponents set.
	 */
	static void OnSourceExited(UDynamicWindSubsystem& Subsystem, UInstancedSkinnedMeshComponent* Component, FComponentState& State)
	{
		const TWeakObjectPtr<UInstancedSkinnedMeshComponent> Key(Component);

		for (FCoverageSourceId Source : State.CoveringSources.Array())
		{
			switch (Source.Kind)
			{
			case ECoverageSourceKind::Force:
				if (Subsystem.Forces.IsValidIndex(Source.Index))
				{
					OnSourceExited(Source, Component, State);
					Subsystem.Forces[Source.Index].CoveredComponents.Remove(Key);
				}
				break;
			case ECoverageSourceKind::PushCapsule:
				if (Subsystem.PushCapsules.IsValidIndex(Source.Index))
				{
					OnSourceExited(Source, Component, State);
					Subsystem.PushCapsules[Source.Index].CoveredComponents.Remove(Key);
				}
				break;
			}
		}
	}

	/**
	 * Enter a single source into a single component. Walks the component's instance
	 * octree against the source's query bounds, gates each candidate with the trait's
	 * per-instance overlap test, marks matching instances as covered, and allocates a
	 * track on first coverage.
	 */
	template <typename TParameters>
	static bool OnSourceEntered(UDynamicWindSubsystem& Subsystem, int32 SourceIndex,
	                            UInstancedSkinnedMeshComponent* Component, FComponentState& State)
	{
		using FTraits = TCoverageSourceTraits<TParameters>;

		auto& Sources = FTraits::GetSources(Subsystem);
		if (!Sources.IsValidIndex(SourceIndex) || !IsValid(Component))
		{
			return false;
		}

		UDynamicWindDataInstance* DataInstance = Cast<UDynamicWindDataInstance>(Component->GetTransformProvider());
		if (!DataInstance)
		{
			return false;
		}

		const FCoverageSourceId Source{ FTraits::Kind, SourceIndex };
		State.CoveringSources.Add(Source);

		const TParameters& Params = Sources[SourceIndex].Data;
		const float Margin = InstanceCoverageMarginCm;
		const FBoxCenterAndExtent QueryBounds = FTraits::GetInstanceQueryBounds(Params, Margin);

		Subsystem.EnsureInstanceOctreeBuilt(Component, State);
		if (!State.InstanceOctreePtr.IsValid())
		{
			return true;
		}

		State.InstanceOctreePtr->Octree.FindElementsWithBoundsTest(QueryBounds,
			[&](const FInstanceOctreeElement& Element)
			{
				if (!FTraits::OverlapsInstance(Params, Margin, Element.Bounds))
				{
					return;
				}

				const FPrimitiveInstanceId InstanceId = Element.InstanceId;
				if (!InstanceId.IsValid())
				{
					return;
				}

				FInstanceTrackInfo& Info = State.Instances.FindOrAdd(InstanceId);
				Info.CoveringSources.Add(Source);
				Info.DecayDeadline = 0.0;

				if (Info.TrackIndex == INDEX_NONE)
				{
					FTransform InstanceXfm;
					FTransform3f InstanceToWorld = FTransform3f::Identity;
					if (Component->GetInstanceTransform(InstanceId, InstanceXfm, /*bWorldSpace=*/ true))
					{
						InstanceToWorld = FTransform3f(InstanceXfm);
					}
					Info.TrackIndex = DataInstance->AllocateTrack(InstanceToWorld);
					Component->SetInstanceAnimationIndex(InstanceId, Info.TrackIndex);
				}
			});

		return true;
	}

	/**
	 * Enter every existing source of this kind into a component, used when a component
	 * registers and may already overlap sources that were registered earlier.
	 */
	template <typename TParameters>
	static void OnSourceEntered(UDynamicWindSubsystem& Subsystem,
	                            UInstancedSkinnedMeshComponent* Component, FComponentState& State)
	{
		using FTraits = TCoverageSourceTraits<TParameters>;

		auto& Sources = FTraits::GetSources(Subsystem);
		const float Margin = InstanceCoverageMarginCm;
		for (typename TSparseArray<TCoverageSlot<TParameters>>::TIterator It(Sources); It; ++It)
		{
			const FCoverageSourceId Source{ FTraits::Kind, It.GetIndex() };
			if (State.CoveringSources.Contains(Source))
			{
				continue;
			}

			// Coarse component-vs-source bounds check using the trait's per-instance test
			// against the component's bounds as a sphere proxy.
			if (FTraits::OverlapsInstance(It->Data, Margin, Component->Bounds))
			{
				// Only register the slot reverse-link if per-source coverage actually committed.
				// Otherwise CoveredComponents accumulates stale entries that the unregister path
				// can't clean up (it iterates CoveringSources, which the early-return paths skipped).
				if (OnSourceEntered<TParameters>(Subsystem, It.GetIndex(), Component, State))
				{
					It->CoveredComponents.Add(Component);
				}
			}
		}
	}

	/**
	 * Re-evaluate every component's coverage when a source's spatial extent changes.
	 */
	template <typename TParameters>
	static void OnSourceSpatialChanged(UDynamicWindSubsystem& Subsystem, int32 SourceIndex)
	{
		using FTraits = TCoverageSourceTraits<TParameters>;

		auto& Sources = FTraits::GetSources(Subsystem);
		if (!Sources.IsValidIndex(SourceIndex))
		{
			return;
		}

		const FCoverageSourceId Source{ FTraits::Kind, SourceIndex };
		const TParameters& Params = Sources[SourceIndex].Data;
		const float Margin = InstanceCoverageMarginCm;

		TArray<UInstancedSkinnedMeshComponent*> NowOverlapping;
		FTraits::GatherOverlappingComponents(Subsystem, Params, Margin, NowOverlapping);

		TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>> NowSet;
		NowSet.Reserve(NowOverlapping.Num());
		for (UInstancedSkinnedMeshComponent* Comp : NowOverlapping)
		{
			if (Subsystem.FindComponentState(Comp))
			{
				NowSet.Add(Comp);
			}
		}

		auto& Slot = Sources[SourceIndex];

		for (const auto& Key : Slot.CoveredComponents)
		{
			if (NowSet.Contains(Key))
			{
				continue;
			}

			UInstancedSkinnedMeshComponent* Comp = Key.Get();
			if (!Comp)
			{
				continue;
			}

			if (auto* CompState = Subsystem.FindComponentState(Comp))
			{
				OnSourceExited(Source, Comp, *CompState);
			}
		}

		for (auto NowIt = NowSet.CreateIterator(); NowIt; ++NowIt)
		{
			const auto& Key = *NowIt;
			if (Slot.CoveredComponents.Contains(Key))
			{
				continue;
			}

			UInstancedSkinnedMeshComponent* Comp = Key.Get();
			if (!Comp)
			{
				NowIt.RemoveCurrent();
				continue;
			}

			if (auto* CompState = Subsystem.FindComponentState(Comp))
			{
				// Drop the entry if per-source coverage didn't commit so the moved-in
				// CoveredComponents set stays in sync with each component's CoveringSources.
				if (!OnSourceEntered<TParameters>(Subsystem, SourceIndex, Comp, *CompState))
				{
					NowIt.RemoveCurrent();
				}
			}
			else
			{
				NowIt.RemoveCurrent();
			}
		}

		const float GracePeriod = FMath::Max(CVarDynamicWindTrackGracePeriod.GetValueOnAnyThread(), 0.0f);
		const double Now = FApp::GetCurrentTime();

		for (const auto& Key : Slot.CoveredComponents)
		{
			if (!NowSet.Contains(Key))
			{
				continue;
			}

			UInstancedSkinnedMeshComponent* Comp = Key.Get();
			if (!Comp)
			{
				continue;
			}

			auto* CompState = Subsystem.FindComponentState(Comp);
			if (!CompState)
			{
				continue;
			}

			const USkinnedAsset* SkinnedAsset = Comp->GetSkinnedAsset();
			const FBoxSphereBounds SkeletonBounds = SkinnedAsset
				? SkinnedAsset->GetBounds()
				: FBoxSphereBounds(FVector::ZeroVector, FVector(50.0), 50.0);

			for (auto It = CompState->Instances.CreateIterator(); It; ++It)
			{
				FInstanceTrackInfo& Info = It.Value();
				if (!Info.CoveringSources.Contains(Source))
				{
					continue;
				}

				const FPrimitiveInstanceId InstanceId = It.Key();
				FTransform InstanceXfm;
				if (!Comp->GetInstanceTransform(InstanceId, InstanceXfm, /*bWorldSpace=*/ true))
				{
					continue;
				}

				const FBoxSphereBounds InstanceBounds = SkeletonBounds.TransformBy(InstanceXfm);

				if (!FTraits::OverlapsInstance(Params, Margin, InstanceBounds))
				{
					Info.CoveringSources.Remove(Source);
					if (Info.CoveringSources.IsEmpty())
					{
						Info.DecayDeadline = Now + GracePeriod;
					}
				}
			}

			OnSourceEntered<TParameters>(Subsystem, SourceIndex, Comp, *CompState);
		}

		Slot.CoveredComponents = MoveTemp(NowSet);
	}

	template <typename TParameters>
	static typename TCoverageSourceTraits<TParameters>::FHandle RegisterSource(UDynamicWindSubsystem& Subsystem, const TParameters& Params)
	{
		using FTraits = TCoverageSourceTraits<TParameters>;

		auto& Sources = FTraits::GetSources(Subsystem);
		TCoverageSlot<TParameters> NewSlot;
		NewSlot.Data = Params;
		const int32 Index = Sources.Add(MoveTemp(NewSlot));

		typename FTraits::FHandle Handle;
		Handle.Index      = Index;
		Handle.Generation = Sources[Index].Generation;

		OnSourceSpatialChanged<TParameters>(Subsystem, Index);
		return Handle;
	}

	template <typename TParameters>
	static void UpdateSource(UDynamicWindSubsystem& Subsystem, typename TCoverageSourceTraits<TParameters>::FHandle Handle, const TParameters& Params)
	{
		using FTraits = TCoverageSourceTraits<TParameters>;

		auto& Sources = FTraits::GetSources(Subsystem);
		if (!Sources.IsValidIndex(Handle.Index))
		{
			return;
		}

		auto& Slot = Sources[Handle.Index];
		if (Slot.Generation != Handle.Generation)
		{
			return;
		}

		const bool bSpatialChanged = FTraits::IsSpatialChange(Slot.Data, Params);
		Slot.Data = Params;
		if (bSpatialChanged)
		{
			OnSourceSpatialChanged<TParameters>(Subsystem, Handle.Index);
		}
	}

	template <typename TParameters>
	static void ReleaseSource(UDynamicWindSubsystem& Subsystem, typename TCoverageSourceTraits<TParameters>::FHandle Handle)
	{
		using FTraits = TCoverageSourceTraits<TParameters>;

		auto& Sources = FTraits::GetSources(Subsystem);
		if (!Sources.IsValidIndex(Handle.Index))
		{
			return;
		}

		auto& Slot = Sources[Handle.Index];
		if (Slot.Generation != Handle.Generation)
		{
			return;
		}

		const FCoverageSourceId Source{ FTraits::Kind, Handle.Index };
		for (const TWeakObjectPtr<UInstancedSkinnedMeshComponent>& Key : Slot.CoveredComponents.Array())
		{
			if (UInstancedSkinnedMeshComponent* Comp = Key.Get())
			{
				if (FComponentState* CompState = Subsystem.FindComponentState(Comp))
				{
					OnSourceExited(Source, Comp, *CompState);
				}
			}
		}

		++Slot.Generation;
		Sources.RemoveAt(Handle.Index);
	}
};

//
// Component register / unregister
//

void UDynamicWindSubsystem::OnComponentRegistered(UInstancedSkinnedMeshComponent* Component)
{
	if (!IsValid(Component) || Component->GetWorld() != GetWorld())
	{
		return;
	}

	UTransformProviderData* CurrentProvider = Component->GetTransformProvider();

	// UDynamicWindDataInstance inherits from UDynamicWindData, so a plain Cast<UDynamicWindData>
	// would silently accept an already-promoted instance and pass it back as ParentData,
	// corrupting the parent-provider chain. The component is already promoted, nothing to do.
	if (Cast<UDynamicWindDataInstance>(CurrentProvider))
	{
		return;
	}

	UDynamicWindData* WindData = Cast<UDynamicWindData>(CurrentProvider);
	if (!WindData)
	{
		return;
	}

	USkinnedAsset* SkinnedAsset = Component->GetSkinnedAsset();
	if (!IsValid(SkinnedAsset))
	{
		return;
	}

	UDynamicWindDataInstance* DataInstance = GetOrCreateDataInstance(WindData, SkinnedAsset);
	if (!DataInstance)
	{
		return;
	}

	DataInstanceToComponents.FindOrAdd(DataInstance).Add(Component);
	Component->SetTransformProvider(DataInstance);

	FComponentState& State = EnsureComponentState(Component);
	State.Component = Component;

	// We deliberately don't insert into ComponentOctreePtr here. USceneComponent broadcasts
	// TransformUpdated immediately after register completes (via UpdateComponentToWorld),
	// so OnComponentTransformChanged handles the octree insertion exactly once for every
	// registration. Doing it in both spots would double-insert.
	if (!Component->TransformUpdated.IsBoundToObject(this))
	{
		Component->TransformUpdated.AddUObject(this, &UDynamicWindSubsystem::OnComponentTransformUpdated);
	}
}

void UDynamicWindSubsystem::OnComponentUnregistered(UInstancedSkinnedMeshComponent* Component)
{
	if (!Component || Component->GetWorld() != GetWorld())
	{
		return;
	}

	const TWeakObjectPtr<UInstancedSkinnedMeshComponent> Key(Component);
	FComponentState* State = FindComponentState(Component);
	if (!State)
	{
		return;
	}

	Component->TransformUpdated.RemoveAll(this);

	if (ComponentOctreePtr && State->OctreeId.IsValidId())
	{
		ComponentOctreePtr->Octree.RemoveElement(State->OctreeId);
		State->OctreeId = FOctreeElementId2{};
	}

	FCoverageOps::OnSourceExited(*this, Component, *State);

	UDynamicWindDataInstance* DataInstance = Cast<UDynamicWindDataInstance>(Component->GetTransformProvider());
	if (DataInstance)
	{
		if (TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>>* ComponentSet = DataInstanceToComponents.Find(DataInstance))
		{
			ComponentSet->Remove(Key);
		}
		ReleaseDataInstanceIfEmpty(DataInstance);
	}

	Components.Remove(Key);
}

bool UDynamicWindSubsystem::IsOverlapping(FCoverageSourceId Source, UInstancedSkinnedMeshComponent* Component) const
{
	switch (Source.Kind)
	{
	case ECoverageSourceKind::Force:
		if (!Forces.IsValidIndex(Source.Index))
		{
			return false;
		}
		return TCoverageSourceTraits<FDynamicWindForceParameters>::OverlapsInstance(
			Forces[Source.Index].Data, InstanceCoverageMarginCm, Component->Bounds);

	case ECoverageSourceKind::PushCapsule:
		if (!PushCapsules.IsValidIndex(Source.Index))
		{
			return false;
		}
		return TCoverageSourceTraits<FDynamicWindPushCapsuleParameters>::OverlapsInstance(
			PushCapsules[Source.Index].Data, InstanceCoverageMarginCm, Component->Bounds);
	}
	return false;
}

void UDynamicWindSubsystem::OnComponentTransformUpdated(USceneComponent* UpdatedComponent, EUpdateTransformFlags, ETeleportType)
{
	if (auto* Comp = Cast<UInstancedSkinnedMeshComponent>(UpdatedComponent))
	{
		OnComponentTransformChanged(Comp);
	}
}

void UDynamicWindSubsystem::OnComponentTransformChanged(UInstancedSkinnedMeshComponent* Component)
{
	if (!IsValid(Component) || Component->GetWorld() != GetWorld())
	{
		return;
	}

	FComponentState* State = FindComponentState(Component);
	if (!State)
	{
		return;
	}

	// Refresh component-octree element with current bounds. Same flow handles first-time
	// add (no OctreeId yet) and post-move updates.
	if (ComponentOctreePtr)
	{
		if (State->OctreeId.IsValidId())
		{
			ComponentOctreePtr->Octree.RemoveElement(State->OctreeId);
			State->OctreeId = FOctreeElementId2{};
		}

		FComponentOctreeElement Element;
		Element.State  = State;
		Element.Bounds = Component->Bounds;
		ComponentOctreePtr->Octree.AddElement(Element);
	}

	// Instance-octree is built lazily from world-space instance bounds; invalidate so
	// the next coverage query rebuilds it against the new component transform.
	State->InstanceOctreePtr.Reset();

	// Refresh per-track InstanceToWorld so the render provider transforms forces against
	// the post-move instance positions.
	if (UDynamicWindDataInstance* DataInstance = Cast<UDynamicWindDataInstance>(Component->GetTransformProvider()))
	{
		bool bAnyUpdated = false;
		for (auto& [InstanceId, Info] : State->Instances)
		{
			if (Info.TrackIndex == INDEX_NONE)
			{
				continue;
			}
			FTransform InstanceXfm;
			if (Component->GetInstanceTransform(InstanceId, InstanceXfm, true))
			{
				DataInstance->UpdateTrack(Info.TrackIndex, FTransform3f(InstanceXfm));
				bAnyUpdated = true;
			}
		}
		if (bAnyUpdated)
		{
			DataInstance->SubmitChanges();
		}
	}

	// Pass 1: drop sources that no longer overlap. Iterate a snapshot because the
	// covering set mutates as we exit sources.
	for (FCoverageSourceId Source : State->CoveringSources.Array())
	{
		if (IsOverlapping(Source, Component))
		{
			continue;
		}

		switch (Source.Kind)
		{
		case ECoverageSourceKind::Force:
			if (Forces.IsValidIndex(Source.Index))
			{
				Forces[Source.Index].CoveredComponents.Remove(Component);
			}
			break;
		case ECoverageSourceKind::PushCapsule:
			if (PushCapsules.IsValidIndex(Source.Index))
			{
				PushCapsules[Source.Index].CoveredComponents.Remove(Component);
			}
			break;
		}
		FCoverageOps::OnSourceExited(Source, Component, *State);
	}

	// Pass 2: enter sources that now overlap. The all-sources OnSourceEntered overload
	// skips sources already in CoveringSources, so this is safe to call after Pass 1.
	FCoverageOps::OnSourceEntered<FDynamicWindForceParameters>(*this, Component, *State);
	FCoverageOps::OnSourceEntered<FDynamicWindPushCapsuleParameters>(*this, Component, *State);
}

void UDynamicWindSubsystem::OnComponentSetTransformProvider(UInstancedSkinnedMeshComponent* Component, UTransformProviderData* NewProvider)
{
	if (!IsValid(Component) || Component->GetWorld() != GetWorld())
	{
		return;
	}

	// Subsystem-initiated swaps assign a DataInstance — recursion guard.
	if (Cast<UDynamicWindDataInstance>(NewProvider))
	{
		return;
	}

	// The provider swap has already happened on the component side, so reading the old
	// DataInstance off the component would return the *new* provider. Find the previous
	// DataInstance via our own tracking and release the reference before tearing down
	// component state.
	for (auto It = DataInstanceToComponents.CreateIterator(); It; ++It)
	{
		if (UDynamicWindDataInstance* PreviousDataInstance = It->Key.Get())
		{
			if (It->Value.Remove(Component) > 0)
			{
				ReleaseDataInstanceIfEmpty(PreviousDataInstance);
				break;
			}
		}
	}

	OnComponentUnregistered(Component);

	if (Cast<UDynamicWindData>(NewProvider))
	{
		OnComponentRegistered(Component);
	}
}

//
// Force
//

void UDynamicWindSubsystem::PushForcesToProvider()
{
	if (!TransformProvider.IsValid())
	{
		return;
	}

	TArray<FDynamicWindForce> Snapshot;
	Snapshot.Reserve(Forces.Num());
	for (TSparseArray<FForceSlot>::TConstIterator It(Forces); It; ++It)
	{
		const FDynamicWindForceParameters& Src = It->Data;
		FDynamicWindForce& Dst = Snapshot.AddDefaulted_GetRef();
		Dst.Origin        = FVector3f(Src.Origin);
		Dst.Strength      = Src.Strength;
		Dst.Radius        = Src.Radius;
		Dst.FalloffPower  = Src.FalloffPower;
	}

	ENQUEUE_RENDER_COMMAND(DynamicWindUpdateForces)(
		[Provider = TransformProvider, Snap = MoveTemp(Snapshot)](FRHICommandListImmediate&) mutable
		{
			Provider->SetForces(MoveTemp(Snap));
		});
}

FDynamicWindForceHandle UDynamicWindSubsystem::RegisterForce(const FDynamicWindForceParameters& Params)
{
	EnsureComponentOctree();
	const FDynamicWindForceHandle Handle = FCoverageOps::RegisterSource<FDynamicWindForceParameters>(*this, Params);
	PushForcesToProvider();
	return Handle;
}

void UDynamicWindSubsystem::UpdateForce(FDynamicWindForceHandle Handle, const FDynamicWindForceParameters& Params)
{
	FCoverageOps::UpdateSource<FDynamicWindForceParameters>(*this, Handle, Params);
	PushForcesToProvider();
}

void UDynamicWindSubsystem::ReleaseForce(FDynamicWindForceHandle Handle)
{
	FCoverageOps::ReleaseSource<FDynamicWindForceParameters>(*this, Handle);
	PushForcesToProvider();
}

//
// Push capsule
//

void UDynamicWindSubsystem::PushCapsulesToProvider()
{
	if (!TransformProvider.IsValid())
	{
		return;
	}

	TArray<FDynamicWindPushCapsule> Snapshot;
	Snapshot.Reserve(PushCapsules.Num());
	for (TSparseArray<FPushCapsuleSlot>::TConstIterator It(PushCapsules); It; ++It)
	{
		const FDynamicWindPushCapsuleParameters& Src = It->Data;
		FDynamicWindPushCapsule& Dst = Snapshot.AddDefaulted_GetRef();
		Dst.A                  = FVector3f(Src.A);
		Dst.B                  = FVector3f(Src.B);
		Dst.Radius             = Src.Radius;
		Dst.Strength           = Src.Strength;
		Dst.PenetrationFalloff = Src.PenetrationFalloff;
	}

	ENQUEUE_RENDER_COMMAND(DynamicWindUpdatePushCapsules)(
		[Provider = TransformProvider, Snap = MoveTemp(Snapshot)](FRHICommandListImmediate&) mutable
		{
			Provider->SetPushCapsules(MoveTemp(Snap));
		});
}

FDynamicWindPushCapsuleHandle UDynamicWindSubsystem::RegisterPushCapsule(const FDynamicWindPushCapsuleParameters& Params)
{
	EnsureComponentOctree();
	const FDynamicWindPushCapsuleHandle Handle = FCoverageOps::RegisterSource<FDynamicWindPushCapsuleParameters>(*this, Params);
	PushCapsulesToProvider();
	return Handle;
}

void UDynamicWindSubsystem::UpdatePushCapsule(FDynamicWindPushCapsuleHandle Handle, const FDynamicWindPushCapsuleParameters& Params)
{
	FCoverageOps::UpdateSource<FDynamicWindPushCapsuleParameters>(*this, Handle, Params);
	PushCapsulesToProvider();
}

void UDynamicWindSubsystem::ReleasePushCapsule(FDynamicWindPushCapsuleHandle Handle)
{
	FCoverageOps::ReleaseSource<FDynamicWindPushCapsuleParameters>(*this, Handle);
	PushCapsulesToProvider();
}

//
// Track decay tick
//

bool UDynamicWindSubsystem::TickTrackDecay(float /*DeltaTime*/)
{
	const double Now = FApp::GetCurrentTime();

	for (TPair<TWeakObjectPtr<UInstancedSkinnedMeshComponent>, TPimplPtr<FComponentState>>& Pair : Components)
	{
		FComponentState* State = Pair.Value.Get();
		if (!State)
		{
			continue;
		}

		UInstancedSkinnedMeshComponent* Component = Pair.Key.Get();
		if (!IsValid(Component))
		{
			continue;
		}

		UDynamicWindDataInstance* DataInstance = Cast<UDynamicWindDataInstance>(Component->GetTransformProvider());

		for (auto It = State->Instances.CreateIterator(); It; ++It)
		{
			FComponentState::FInstanceTrackInfo& Info = It.Value();
			if (!Info.CoveringSources.IsEmpty() || Info.DecayDeadline <= 0.0)
			{
				continue; // Active or already reclaimed.
			}

			if (Now < Info.DecayDeadline)
			{
				continue; // Still in grace period.
			}

			if (Info.TrackIndex != INDEX_NONE && DataInstance)
			{
				DataInstance->DeallocateTrack(Info.TrackIndex);
			}

			Component->SetInstanceAnimationIndex(It.Key(), 0);
			It.RemoveCurrent();
		}

		if (DataInstance)
		{
			DataInstance->SubmitChanges();
		}
	}

#if STATS
	uint32 TotalRegisteredInstances = 0;
	uint32 TotalPromotedInstances = 0;
	SIZE_T TotalOctreeBytes = ComponentOctreePtr ? ComponentOctreePtr->Octree.GetSizeBytes() : 0;

	for (const auto& [WeakComp, StatePtr] : Components)
	{
		if (!StatePtr)
		{
			continue;
		}

		if (const UInstancedSkinnedMeshComponent* Comp = WeakComp.Get())
		{
			TotalRegisteredInstances += uint32(Comp->GetInstanceCount());
		}

		TotalPromotedInstances += uint32(StatePtr->Instances.Num());

		if (StatePtr->InstanceOctreePtr.IsValid())
		{
			TotalOctreeBytes += StatePtr->InstanceOctreePtr->Octree.GetSizeBytes();
		}
	}

	SET_DWORD_STAT(STAT_DynamicWind_ActiveForces,        Forces.Num());
	SET_DWORD_STAT(STAT_DynamicWind_ActivePushCapsules,  PushCapsules.Num());
	SET_DWORD_STAT(STAT_DynamicWind_ActiveComponents,    Components.Num());
	SET_DWORD_STAT(STAT_DynamicWind_RegisteredInstances, TotalRegisteredInstances);
	SET_DWORD_STAT(STAT_DynamicWind_PromotedInstances,   TotalPromotedInstances);
	SET_MEMORY_STAT(STAT_DynamicWind_OctreeMemory,       TotalOctreeBytes);
#endif

	return true; // Keep ticking.
}

//
// Transform provider lifecycle
//

void UDynamicWindSubsystem::CreateTransformProvider(UWorld& World)
{
	if (FSceneInterface* Scene = World.Scene)
	{
		if (FScene* RenderScene = Scene->GetRenderScene())
		{
			TransformProvider = MakeShared<FDynamicWindTransformProvider, ESPMode::ThreadSafe>(*RenderScene);

			// Transform provider must be registered on the render thread
			ENQUEUE_RENDER_COMMAND(RegisterDynamicWindProvider)
			(
				[ProviderToRegister = TransformProvider](FRHICommandListImmediate&)
				{
					ProviderToRegister->Register();
				}
			);
		}
	}
}

void UDynamicWindSubsystem::ReleaseTransformProvider()
{
	if (TransformProvider.IsValid())
	{
		// Transform provider must be unregistered and destroyed on the render thread
		ENQUEUE_RENDER_COMMAND(UnregisterAndDestroyDynamicWindProvider)
		(
			[ProviderToDestroy = MoveTemp(TransformProvider)](FRHICommandListImmediate&) mutable
			{
				ProviderToDestroy->Unregister();
				ProviderToDestroy.Reset(); // should be the last reference out
			}
		);
	}
}