// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFNotifyInjectionSiteAnimNode.h"

#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFNotifyDispatcherComponent.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFNotifyInjectionSiteAnimNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFNotifyInjectionSiteAnimNode>(Context, *this);
	}

	FUAFNotifyInjectionSiteAnimNode::FUAFNotifyInjectionSiteAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFNotifyInjectionSiteAnimNodeDesc& InDesc)
		: FUAFAnimNode(Context)
		, SiteTag(InDesc.SiteTag)
	{
		InitializeAs<FUAFNotifyInjectionSiteAnimNode>(Context);

		if (const FUAFAnimNodeDesc* BaseData = InDesc.Base.Get().GetPtr())
		{
			if (const FUAFAnimNodePtr BaseChild = BaseData->CreateInstance(Context))
			{
				AddChild(BaseChild);
			}
		}

		if (!HasChildren())
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNode::PreUpdate(Context);

		HandleModifierDespawns(Context);
		HandleModifierSpawns(Context);
	}

	FUAFNotifyInjectionSiteAnimNode::~FUAFNotifyInjectionSiteAnimNode()
	{
		// Dying with live slots: pull their queued despawns so the ids cannot outlive their consumer.
		FUAFNotifyDispatcherComponent* Dispatcher = GetCachedComponent<FUAFNotifyDispatcherComponent>();
		if (Dispatcher != nullptr)
		{
			for (const FInjectedSlot& Slot : InjectedSlots)
			{
				Dispatcher->GetPendingModifierDespawns().RemoveSingle(Slot.NotifySpanId);
			}
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::BeginDestroy(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNode::BeginDestroy(Context);

		// The injected modifiers are part of our sub-graph, release them so they are destroyed before we are
		// The slots stay, our destructor still needs their span ids
		for (FInjectedSlot& Slot : InjectedSlots)
		{
			Slot.Modifier = nullptr;
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::HandleModifierDespawns(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFNotifyDispatcherComponent* Dispatcher = GetCachedComponent<FUAFNotifyDispatcherComponent>();

		for (int32 SlotIndex = InjectedSlots.Num() - 1; SlotIndex >= 0; --SlotIndex)
		{
			if (Dispatcher->GetPendingModifierDespawns().RemoveSingle(InjectedSlots[SlotIndex].NotifySpanId) > 0)
			{
				FUAFModifierAnimNode* Modifier = CastChecked<FUAFModifierAnimNode>(InjectedSlots[SlotIndex].Modifier.GetReference());
				FUAFAnimNode* ModifierParent = InjectedSlots[SlotIndex].Modifier->GetParent();

				// We need to detach the child first to re-parent it.
				// The modifier is destroyed below, so it needs no null pose to stand in for the child.
				const FUAFAnimNodePtr Child = Modifier->GetChild();
				Modifier->ClearChild();

				// Reparent the old child to new parent.
				if (ModifierParent == this)
				{
					SetChildAt(0, Child);
				}
				else
				{
					CastChecked<FUAFModifierAnimNode>(ModifierParent)->SetChild(Context, Child);
				}

				InjectedSlots.RemoveAt(SlotIndex);
			}
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::HandleModifierSpawns(FUAFAnimGraphUpdateContext& Context)
	{
		if (!ensureMsgf(GetNumChildren() > 0 && GetChildAt(0).IsValid(),
			TEXT("Notify injection site '%s' has no Base input."), *SiteTag.ToString()))
		{
			return;
		}

		TArray<FUAFNotifyModifierSpawnRequest>& PendingModifierSpawns = GetCachedComponent<FUAFNotifyDispatcherComponent>()->GetPendingModifierSpawns();
		for (int32 Index = PendingModifierSpawns.Num() - 1; Index >= 0; --Index)
		{
			FUAFNotifyModifierSpawnRequest& Request = PendingModifierSpawns[Index];
			if (Request.SiteTag != SiteTag)
			{
				continue;
			}

			const bool bIsModifierDesc = Request.NodeDesc.IsValid() && Request.NodeDesc.GetScriptStruct()->IsChildOf(FUAFModifierAnimNodeDesc::StaticStruct());
			if (ensureMsgf(bIsModifierDesc, TEXT("Notify injection site '%s' can only spawn modifier node descs."), *SiteTag.ToString()))
			{
				const FUAFAnimNodePtr NewNode = Request.NodeDesc.Get<FUAFAnimNodeDesc>().CreateInstance(Context);
				FUAFModifierAnimNode* NewModifier = NewNode ? Cast<FUAFModifierAnimNode>(NewNode.GetReference()) : nullptr;
				if (ensureMsgf(NewModifier != nullptr, TEXT("Notify injection site '%s' spawned a node that is not a modifier."), *SiteTag.ToString()))
				{
					// We need to detach the child first to re-parent it.
					const FUAFAnimNodePtr ChainHead = GetChildAt(0);
					SetChildAt(0, nullptr);

					// Reparent our child to the newly spawned modifier
					NewModifier->SetChild(Context, ChainHead);
					SetChildAt(0, NewNode);

					FInjectedSlot& Slot = InjectedSlots.AddDefaulted_GetRef();
					Slot.NotifySpanId = Request.SpanIdentity.GetNotifyInstanceID();
					Slot.Modifier = NewNode;
				}
			}

			PendingModifierSpawns.RemoveAt(Index);
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFNotifyInjectionSiteAnimNode::GetDebugName() const
	{
		return FString::Printf(TEXT("Notify Injection Site (%s)"), *SiteTag.ToString());
	}

	UStruct* FUAFNotifyInjectionSiteAnimNode::GetDebugStruct() const
	{
		return FUAFNotifyInjectionSiteAnimNodeDesc::StaticStruct();
	}
#endif
}
