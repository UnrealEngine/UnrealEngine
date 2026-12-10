// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TakeTrackRecordersUtils.h"

#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "HAL/IConsoleManager.h"
#include "UObject/NameTypes.h"
#include "Trace/TakeTrackRecordersTracing.h"

namespace UE::TakeTrackRecordersUtils::Private
{

static bool bRecordComponentAttachments = true;

static FAutoConsoleVariableRef CVarRecordComponentAttachments(
	TEXT("TakeRecorder.RecordComponentAttachments"),
	bRecordComponentAttachments,
	TEXT("When true, attachment changes of scene components added at runtime or as instances, and of class components attached to another actor, are recorded as attach tracks on their component bindings.\n")
	TEXT("Applies to recorders created after the change, so set it before a take starts."),
	ECVF_Default);

bool IsRecordingComponentAttachments()
{
	return bRecordComponentAttachments;
}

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
