// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFNotifyInjectionSiteAnimNode.h"

#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFNotifyDispatcherComponent.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"
#include "UAF/Notify/UAFNotifyInjectedModifierDesc.h"

namespace UE::UAF
{
	// Grants the injection site the changes to the children of other nodes that it needs, and no other access.
	// FUAFAnimNode and FUAFModifierAnimNode keep their child management protected.
	struct FUAFAnimNodeInjectionAccess
	{
		// Gives Modifier a new child, when the modifier below it leaves the chain.
		static void SetModifierChild(FUAFAnimGraphUpdateContext& Context, FUAFModifierAnimNode& Modifier, const FUAFAnimNodePtr& Child)
		{
			Modifier.SetChild(Context, Child);
		}

		// Empties the child slot of a modifier that leaves the chain.
		static void ClearModifierChild(FUAFModifierAnimNode& Modifier)
		{
			Modifier.ClearChild();
		}

		// Empties the slot of Parent that holds Child, to take back a chain from the nodes of a refused injected desc.
		// Only for a parent that leaves the graph before its next update, because a node expects its slots to stay filled.
		static void ClearChildSlot(FUAFAnimNode& Parent, const FUAFAnimNodePtr& Child)
		{
			Parent.SetChildAt(Parent.GetChildren().IndexOfByKey(Child), nullptr);
		}
	};

	FUAFAnimNodePtr FUAFNotifyInjectionSiteAnimNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFNotifyInjectionSiteAnimNode>(Context, *this);
	}

	FUAFNotifyInjectionSiteAnimNode::FUAFNotifyInjectionSiteAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFNotifyInjectionSiteAnimNodeDesc& InDesc)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFNotifyInjectionSiteAnimNode>(Context);

		// The push holds the tag, so a site without a base still has one.
		PushInjectionSiteAnimOp.SetInjectionSite(this, InDesc.SiteTag);

		if (const FUAFAnimNodeDesc* BaseData = InDesc.Base.Get().GetPtr())
		{
			if (const FUAFAnimNodePtr BaseChild = BaseData->CreateInstance(Context))
			{
				AddChild(BaseChild);
			}
		}

		if (HasChildren())
		{
			InitInjectionSiteScopeAnimOps();
		}
		else
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::InitInjectionSiteScopeAnimOps()
	{
		PushInjectionSiteAnimOp.SetDebugOwner(this);
		PopInjectionSiteAnimOp.SetPushAnimOp(&PushInjectionSiteAnimOp);
		PopInjectionSiteAnimOp.SetDebugOwner(this);

		SetPreAnimOp(&PushInjectionSiteAnimOp);
		SetPostAnimOp(&PopInjectionSiteAnimOp);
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

			// The spawns aimed at us can no longer reach their site. Mark them so that no site claims them: not one made later
			// at our address, and not one in another graph that updates before their span End.
			// Keep the requests: that End cancels them, instead of queuing a despawn that no slot consumes.
			for (FUAFNotifyModifierSpawnRequest& Request : Dispatcher->GetPendingModifierSpawns())
			{
				if (Request.TargetInjectionSite == this)
				{
					Request.TargetInjectionSite = nullptr;
					Request.bTargetDestroyed = true;
				}
			}
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::BeginDestroy(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNode::BeginDestroy(Context);

		// The injected modifiers are part of the sub-graph of the site, release them so they are destroyed before the site.
		// The slots stay, the destructor still needs their span ids.
		for (FInjectedSlot& Slot : InjectedSlots)
		{
			Slot.Container = nullptr;
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::HandleModifierDespawns(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFNotifyDispatcherComponent* Dispatcher = GetCachedComponent<FUAFNotifyDispatcherComponent>();
		if (Dispatcher->GetPendingModifierDespawns().IsEmpty())
		{
			return;
		}

		for (int32 SlotIndex = InjectedSlots.Num() - 1; SlotIndex >= 0; --SlotIndex)
		{
			if (Dispatcher->GetPendingModifierDespawns().RemoveSingle(InjectedSlots[SlotIndex].NotifySpanId) > 0)
			{
				// The container takes the place of the modifier in the chain, and its child is the modifier
				const FUAFAnimNodePtr& Container = InjectedSlots[SlotIndex].Container;
				FUAFModifierAnimNode* Modifier = CastChecked<FUAFModifierAnimNode>(CastChecked<FUAFModifierAnimNode>(Container.GetReference())->GetChild().GetReference());
				FUAFAnimNode* ModifierParent = Container->GetParent();

				// The child is detached first, so that it can take a new parent.
				// The modifier is destroyed below, so it needs no null pose to stand in for the child.
				const FUAFAnimNodePtr Child = Modifier->GetChild();
				FUAFAnimNodeInjectionAccess::ClearModifierChild(*Modifier);

				// Reparent the old child to new parent.
				if (ModifierParent == this)
				{
					SetChildAt(0, Child);
				}
				else
				{
					FUAFAnimNodeInjectionAccess::SetModifierChild(Context, *CastChecked<FUAFModifierAnimNode>(ModifierParent), Child);
				}

				InjectedSlots.RemoveAt(SlotIndex);
			}
		}
	}

	void FUAFNotifyInjectionSiteAnimNode::HandleModifierSpawns(FUAFAnimGraphUpdateContext& Context)
	{
		TArray<FUAFNotifyModifierSpawnRequest>& PendingModifierSpawns = GetCachedComponent<FUAFNotifyDispatcherComponent>()->GetPendingModifierSpawns();
		if (PendingModifierSpawns.IsEmpty())
		{
			return;
		}

		if (!ensureMsgf(GetNumChildren() > 0 && GetChildAt(0).IsValid(),
			TEXT("Notify injection site '%s' has no Base input."), *GetSiteTag().ToString()))
		{
			return;
		}

		for (int32 Index = PendingModifierSpawns.Num() - 1; Index >= 0; --Index)
		{
			FUAFNotifyModifierSpawnRequest& Request = PendingModifierSpawns[Index];
			if (!CanClaimSpawnRequest(Request))
			{
				continue;
			}

			const FUAFNotifyInjectedModifierDesc* InjectedDesc = Request.NodeDesc.GetPtr<FUAFNotifyInjectedModifierDesc>();
			const FName DescName = GetFNameSafe(Request.NodeDesc.GetScriptStruct());
			if (ensureMsgf(InjectedDesc != nullptr,
				TEXT("Notify injection site '%s' can only spawn a FUAFNotifyInjectedModifierDesc, it received '%s'."), *GetSiteTag().ToString(), *DescName.ToString()))
			{
				// The new modifier takes the chain of the site as its child, and takes its place below the site.
				// The chain is detached first, because a node can only have one parent.
				const FUAFAnimNodePtr ChainHead = GetChildAt(0);
				SetChildAt(0, nullptr);

				// The node can keep a reference to its desc, and the request goes away below.
				// The container keeps the desc while the node lives, and holds the node as its child.
				const FUAFAnimNodePtr Container = MakeAnimNode<FUAFAnimNodeDescContainer>(Context, MoveTemp(Request.NodeDesc),
					[&ChainHead](FUAFAnimGraphUpdateContext& UpdateContext, const FInstancedStruct& Desc)
					{
						return Desc.Get<FUAFNotifyInjectedModifierDesc>().CreateInstance(UpdateContext, ChainHead);
					});

				const FUAFModifierAnimNode* NewModifier = Cast<FUAFModifierAnimNode>(CastChecked<FUAFModifierAnimNode>(Container.GetReference())->GetChild().GetReference());
				if (ensureMsgf(NewModifier != nullptr && NewModifier->GetChild() == ChainHead,
					TEXT("Notify injection site '%s' needs a single modifier whose child is the site's chain, '%s' made something else."),
					*GetSiteTag().ToString(), *DescName.ToString()))
				{
					// The container takes the place of the modifier in the chain.
					SetChildAt(0, Container);

					FInjectedSlot& Slot = InjectedSlots.AddDefaulted_GetRef();
					Slot.NotifySpanId = Request.SpanIdentity.GetNotifyInstanceID();
					Slot.Container = Container;
				}
				else
				{
					// A desc that breaks its contract can leave the chain as the child of any node that it made, or of the container.
					// Those nodes leave with the container below and never update, so the slot that held the chain can stay empty.
					if (FUAFAnimNode* ChainHeadParent = ChainHead->GetParent())
					{
						FUAFAnimNodeInjectionAccess::ClearChildSlot(*ChainHeadParent, ChainHead);
					}

					SetChildAt(0, ChainHead);
				}
			}

			PendingModifierSpawns.RemoveAt(Index);
		}
	}

	bool FUAFNotifyInjectionSiteAnimNode::CanClaimSpawnRequest(const FUAFNotifyModifierSpawnRequest& Request) const
	{
		const bool bIsForThisSite = !Request.bTargetDestroyed && (Request.TargetInjectionSite == nullptr || Request.TargetInjectionSite == this);
		return bIsForThisSite && Request.SiteTag == GetSiteTag();
	}

	const FUAFNotifyInjectionSiteAnimNode* FUAFNotifyInjectionSiteAnimNode::FindSiteWithTag(const FGameplayTag& InSiteTag) const
	{
		// A notify can name the tag of a site further out than its nearest site.
		// Ex: Site(FullBody) -> Site(UpperBody) -> sequence player with a FullBody spawn notify.
		// So follow injection site ops up to find the right site for this tag. This only iterates injection sites.
		for (const FUAFPushInjectionSiteAnimOp* PushAnimOp = &PushInjectionSiteAnimOp; PushAnimOp != nullptr; PushAnimOp = PushAnimOp->GetEnclosingPushAnimOp())
		{
			if (PushAnimOp->GetSiteTag() == InSiteTag)
			{
				return PushAnimOp->GetInjectionSite();
			}
		}
		return nullptr;
	}

#if UAF_TRACE_ENABLED
	FString FUAFNotifyInjectionSiteAnimNode::GetDebugName() const
	{
		return FString::Printf(TEXT("Notify Injection Site (%s)"), *GetSiteTag().ToString());
	}

	UStruct* FUAFNotifyInjectionSiteAnimNode::GetDebugStruct() const
	{
		return FUAFNotifyInjectionSiteAnimNodeDesc::StaticStruct();
	}
#endif
}
