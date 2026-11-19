// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Notify/UAFSpawnModifierNotifyHandler.h"

#include "Animation/AnimSequenceBase.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFNotifyDispatcherComponent.h"
#include "Notify/UAFNotifyPayload.h"
#include "UAF/AnimNodes/UAFNotifyInjectionSiteAnimNode.h"
#include "UAF/Notify/UAFSpawnModifierNotifyState.h"
#include "UAFAssetInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSpawnModifierNotifyHandler)

namespace UE::UAF::Notify::Private
{
	static FUAFNotifyDispatcherComponent* GetDispatcher(const FUAFNotifyPayload& InPayload)
	{
		FUAFAssetInstance* VariablesOwner = InPayload.GetVariablesOwner();
		FAnimNextModuleInstance* ModuleInstance = VariablesOwner ? VariablesOwner->GetRootInstance() : nullptr;
		return ModuleInstance ? &ModuleInstance->GetOrAddComponent<FUAFNotifyDispatcherComponent>() : nullptr;
	}
}

UUAFSpawnModifierNotifyHandler::UUAFSpawnModifierNotifyHandler(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetNotifyClass(UUAFSpawnModifierNotifyState::StaticClass());

	// No class filtering: each span instance spawns its own node, so every instance must fire.
	SetFilterMode(EUAFNotifyFilterMode::FireAll);

	// Fire one frame early from the predicted look-ahead so the queued spawn lands at this frame begin.
	SetIsImmediate(true);
}

void UUAFSpawnModifierNotifyHandler::HandleNotifyBegin(UAnimNotifyState* NotifyState, const FUAFNotifyPayload& Payload)
{
	using namespace UE::UAF;
	using namespace UE::UAF::Notify::Private;

	const UUAFSpawnModifierNotifyState* SpawnNotify = Cast<UUAFSpawnModifierNotifyState>(NotifyState);
	FUAFAssetInstance* VariablesOwner = Payload.GetVariablesOwner();
	FAnimNextModuleInstance* ModuleInstance = VariablesOwner ? VariablesOwner->GetRootInstance() : nullptr;
	if (SpawnNotify == nullptr || ModuleInstance == nullptr)
	{
		return;
	}

	if (!ensureMsgf(SpawnNotify->SiteTag.IsValid(),
		TEXT("UAF Spawn Modifier Notify '%s' has no injection site tag. A tagged site is required. Anim: '%s'"),
		*GetNameSafe(SpawnNotify), *GetNameSafe(Payload.GetAnimation())))
	{
		return;
	}

	// Payload is valid only for this dispatch - MakeModifierNodeDesc bakes what the node needs.
	TInstancedStruct<UE::UAF::FUAFNotifyInjectedModifierDesc> NodeDesc = SpawnNotify->MakeModifierNodeDesc(Payload);
	if (!ensureMsgf(NodeDesc.IsValid(), TEXT("UAF Spawn Modifier Notify '%s' produced no node desc."), *GetNameSafe(SpawnNotify)))
	{
		return;
	}

	FUAFNotifyModifierSpawnRequest Request;
	Request.SiteTag = SpawnNotify->SiteTag;
	Request.NodeDesc = static_cast<const FInstancedStruct&>(NodeDesc);
	Request.SpanIdentity = Payload.GetEventReference();

	// The nearest site around the player with the notify's tag claims the request. With none, any site with the tag may.
	// The payload's site is always a site node, and it is alive while its Begin is dispatched.
	if (const FUAFNotifyInjectionSiteAnimNode* NearestSite = static_cast<const FUAFNotifyInjectionSiteAnimNode*>(Payload.GetInjectionSite()))
	{
		Request.TargetInjectionSite = NearestSite->FindSiteWithTag(Request.SiteTag);
	}

	// Queue the spawn request for the next frame begin so the site spawns that frame, matching the old begin-execution dispatch.
	ModuleInstance->QueueTaskNextBeginAnimTick([ModuleInstance, Request = MoveTemp(Request)]() mutable
	{
		ModuleInstance->GetOrAddComponent<FUAFNotifyDispatcherComponent>().RequestSpawnModifierNode(MoveTemp(Request));
	});
}

void UUAFSpawnModifierNotifyHandler::HandleNotifyEnd(UAnimNotifyState* NotifyState, const FUAFNotifyPayload& Payload)
{
	using namespace UE::UAF::Notify::Private;

	if (FUAFNotifyDispatcherComponent* Dispatcher = GetDispatcher(Payload))
	{
		Dispatcher->RequestDespawnModifierNode(Payload.GetEventReference());
	}
}
