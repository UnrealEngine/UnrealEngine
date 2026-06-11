// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Graph/AnimGraphReference.h"
#include "Graph/WeakAnimGraphReference.h"
#include "TraitCore/Trait.h"
#include "TraitInterfaces/IUpdate.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IGarbageCollection.h"
#include "TraitInterfaces/IHierarchy.h"
#include "UAF/UAFAssetData.h"
#include "UAF/ValueRuntime/ValueBundle.h"

#include "LayerStackTrait.generated.h"

struct FUAFGraphFactoryAsset;

namespace UE::UAF
{
	// Delegate called when a layer's timeline is complete
	using FOnLayerTimelineComplete = TDelegate<void(TConstStructView<FUAFGraphFactoryAsset> InAsset)>;
}

// Data supplied from outside to drive the stack
USTRUCT()
struct FUAFLayerStackElementDesc
{
	GENERATED_BODY()

	// Factory-asset type for the layer's graph
	UPROPERTY(Transient)
	TInstancedStruct<FUAFGraphFactoryAsset> Asset;

	// Graph reference if the graph is externally owned
	UE::UAF::FWeakAnimGraphReference WeakGraphReference;

	// Timeline completion callback
	UE::UAF::FOnLayerTimelineComplete OnLayerTimelineComplete;

	void AddStructReferencedObjects(FReferenceCollector& Collector) const;

	friend bool operator==(const FUAFLayerStackElementDesc& InA, const FUAFLayerStackElementDesc& InB)
	{
		return InA.Asset.GetPtr()->CompareAsset(InB.Asset);
	}
	
	friend uint32 GetTypeHash(const FUAFLayerStackElementDesc& InData)
	{
		return InData.Asset.GetPtr()->GetAssetTypeHash();
	}
};

template<>
struct TStructOpsTypeTraits<FUAFLayerStackElementDesc> : public TStructOpsTypeTraitsBase2<FUAFLayerStackElementDesc>
{
	enum
	{
		WithAddStructReferencedObjects = true,
	};
};

// Internal data used to drive the stack implementation, derived from a FUAFLayerStackElementDesc
USTRUCT()
struct FUAFLayerStackElementProxy
{
	GENERATED_BODY()

	bool IsInitialized() const
	{
		return EnumHasAnyFlags(Flags, EFlags::IsInitialized);
	}

	bool IsAdditive() const
	{
		return EnumHasAnyFlags(Flags, EFlags::IsAdditive);
	}

	bool IsBlendingOut() const
	{
		return EnumHasAnyFlags(Flags, EFlags::IsBlendingOut);
	}

	bool IsNewlyRelevant() const
	{
		return EnumHasAnyFlags(Flags, EFlags::IsNewlyRelevant);
	}

	bool HasTimeline() const
	{
		return EnumHasAnyFlags(Flags, EFlags::HasTimeline);
	}

	bool IsTimelineQueried() const
	{
		return EnumHasAnyFlags(Flags, EFlags::IsTimelineQueried);
	}
	
	bool HasFiniteTimeline() const
	{
		return EnumHasAnyFlags(Flags, EFlags::HasFiniteTimeline);
	}

	bool HasTimelineCompleted() const
	{
		return EnumHasAnyFlags(Flags, EFlags::HasTimelineCompleted);
	}

	void AddStructReferencedObjects(FReferenceCollector& Collector) const;

	// Allocated graph for the stack entry, can be either internally or externally owned
	TSharedPtr<FAnimNextGraphInstance> GraphInstance;

	// Cached ptr to allocated child trait in GraphInstance
	UE::UAF::FTraitPtr GraphChildPtr;

	// Current tracked time (for animations that dont have implemented timelines)
	float CurrentPosition = 0.0f;

	enum class EFlags : uint8
	{
		None                 = 0x00,

		// Flag indicating whether we have attempted to allocate a graph instance for this entry already
		IsInitialized        = 0x01,

		// Cached flag to determine if this is an additive entry, as these need to be treated differently for weight calculations
		IsAdditive           = 0x02,

		// Flag to determine if the branch is blending out
		IsBlendingOut        = 0x04,

		// Flag to determine if the weight of this entry is newly relevant (valid for a frame when it first gets weight)
		IsNewlyRelevant      = 0x08,

		// Flag indicating that the entry has an internal timeline
		HasTimeline          = 0x10,

		// Flag indicating that the timeline has been queried
		IsTimelineQueried    = 0x20,

		// Flag indicating that the entry has a finite timeline
		HasFiniteTimeline    = 0x40,

		// Flag indicating that the timeline has completed
		HasTimelineCompleted = 0x80,
	} Flags = EFlags::None;
};

template<>
struct TStructOpsTypeTraits<FUAFLayerStackElementProxy> : public TStructOpsTypeTraitsBase2<FUAFLayerStackElementProxy>
{
	enum
	{
		WithAddStructReferencedObjects = true,
	};
};

ENUM_CLASS_FLAGS(FUAFLayerStackElementProxy::EFlags);

USTRUCT()
struct FUAFLayerStackElement
{
	GENERATED_BODY()

	// Data supplied from outside to control the stack
	UPROPERTY(Transient)
	FUAFLayerStackElementDesc ElementDesc;

	// Internal state used to drive the stack implementation, derived from ElementDesc
	UPROPERTY(Transient)
	FUAFLayerStackElementProxy Proxy;
};

// UAF 'public interface' to a layer graph with a single input value
USTRUCT()
struct FUAFLayerIncomingValue
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category=Debug)
	FUAFValueBundle Input;
};

/** A trait that handles the implementation of verse::modifier_stack(skeleton) */
USTRUCT(meta = (Hidden, DisplayName = "UAF Layer Stack"))
struct FUAFLayerStackSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()
};

namespace UE::UAF
{

struct FLayerStack_RefreshEvent : public FAnimNextTraitEvent
{
	DECLARE_ANIM_TRAIT_EVENT(FLayerStack_RefreshEvent, FAnimNextTraitEvent)

	explicit FLayerStack_RefreshEvent(TArray<FUAFLayerStackElement>&& InElements)
		: Elements(MoveTemp(InElements))
	{}

	TArray<FUAFLayerStackElement> Elements;
};

struct FLayerStackTrait : FBaseTrait, IUpdate, IEvaluate, IHierarchy, IUpdateTraversal, IGarbageCollection
{
	DECLARE_ANIM_TRAIT(FLayerStackTrait, FBaseTrait)

	struct FInstanceData : FTrait::FInstanceData
	{
		// Root graph instance for the stack
		TSharedPtr<FAnimNextGraphInstance> RootGraphInstance;

		// Current set of stack elements
		TArray<FUAFLayerStackElement> Elements;

		// Dirty flag to respond to messages
		bool bRefreshRequested = false;

		// Whether a new root was found during refresh
		bool bNewRoot = false;
	};

	using FSharedData = FUAFLayerStackSharedData;

	// Event handling impl
	ETraitStackPropagation OnRefreshEvent(const FExecutionContext& Context, FTraitBinding& Binding, FLayerStack_RefreshEvent& Event) const;

	// IUpdate impl
	virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;
	virtual void PostUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

	// IEvaluate impl
	virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;

	// IHierarchy impl
	virtual uint32 GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const override;
	virtual void GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const override;

	// IUpdateTraversal impl
	virtual void QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const override;

	// IGarbageCollection impl
	virtual void AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const override;

	// Refresh element data after an update
	void RefreshElements(FExecutionContext& Context, const FTraitBinding& Binding) const;
};

}
