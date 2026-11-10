// Copyright Epic Games, Inc. All Rights Reserved.

#include "TakeTrackRecordersUtils.h"

#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "UObject/NameTypes.h"
#include "Trace/TakeTrackRecordersTracing.h"

namespace UE::TakeTrackRecordersUtils::Private
{

USceneComponent* GetAttachment(USceneComponent* InComponent, FName& SocketName, FName& ComponentName)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(TakeTrackRecordersUtils::GetAttachment);
	USceneComponent* AttachedComponent = nullptr;
	SocketName = NAME_None;
	ComponentName = NAME_None;
	if (InComponent && InComponent->GetAttachParent() != nullptr)
	{
		AttachedComponent = InComponent->GetAttachParent();
		SocketName = InComponent->GetAttachSocketName();
		ComponentName = InComponent->GetAttachParent()->GetFName();
	}
	return AttachedComponent;
}

AActor* GetAttachment(AActor* InActor, FName& SocketName, FName& ComponentName)
{
	if (USceneComponent* AttachedComponent = GetAttachment(InActor ? InActor->GetRootComponent() : nullptr, SocketName, ComponentName))
	{
		return AttachedComponent->GetOwner();
	}
	return nullptr;
}

} // namespace UE::TakeTrackRecordersUtils::Private
