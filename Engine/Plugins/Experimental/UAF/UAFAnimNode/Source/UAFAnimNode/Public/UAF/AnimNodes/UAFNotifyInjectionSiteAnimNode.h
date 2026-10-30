// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/IUAFNodeComponentCache.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"

#include "UAFNotifyInjectionSiteAnimNode.generated.h"

struct FUAFNotifyDispatcherComponent;

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class FUAFNotifyInjectionSiteAnimNode;

	USTRUCT(DisplayName = "Notify Injection Site")
	struct FUAFNotifyInjectionSiteAnimNodeDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

	public:

		// ~Begin FUAFAnimNodeDesc API
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		// ~End FUAFAnimNodeDesc API

	public:

		// Tag identifying the injection site.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FGameplayTag SiteTag;

		// Source pose the site passes through and injects notify-spawned modifiers on top of.
		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFAnimNodeDescEx Base;
	};

	/** 
	 * Injection point for modifier nodes spawned by immediate notifies. Passthrough by default.
	 * Not a general injection system - scoped to modifiers that a notify spawns and that opt in with a FUAFNotifyInjectedModifierDesc.
	 * @TODO: If we ever get a general injection system. Consider consolidation.
	 * 
	 * Injected modifiers exist on this injection node which is a parent to the base node.
	 * This ensures that modifiers update appropriately w.r.t. the base node.
	 */
	class FUAFNotifyInjectionSiteAnimNode : public FUAFAnimNode, public IUAFNodeComponentCaches<FUAFNotifyDispatcherComponent>
	{
	public:
		UE_API FUAFNotifyInjectionSiteAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFNotifyInjectionSiteAnimNodeDesc& InDesc);

		// Removes any queued despawns for still-live slots; pending entries never outlive their consumer.
		UE_API virtual ~FUAFNotifyInjectionSiteAnimNode() override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		//~ Begin FUAFAnimNode API
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void BeginDestroy(FUAFAnimGraphUpdateContext& Context) override;
		//~ End FUAFAnimNode API

	private:
		// Slot to hold node management info.
		struct FInjectedSlot
		{
			// NotifyInstanceID of the span this modifier serves; ConsumeModifierDespawn keys prune on it.
			int32 NotifySpanId = INDEX_NONE;

			// The container that keeps the desc of the injected modifier alive.
			// Its child is the modifier, which the site removes from the chain when its span ends.
			FUAFAnimNodePtr Container;
		};

		// Called during update for node spans that have ended, removes associated modifier node & does any parent-child swapping needed.
		void HandleModifierDespawns(FUAFAnimGraphUpdateContext& Context);

		// Called during update create modifier nodes injected into this point.
		void HandleModifierSpawns(FUAFAnimGraphUpdateContext& Context);

	private:

		// List modifiers injected along with node management info.
		TArray<FInjectedSlot> InjectedSlots;

		// Site tag from the desc.
		FGameplayTag SiteTag;
	};
}

#undef UE_API
