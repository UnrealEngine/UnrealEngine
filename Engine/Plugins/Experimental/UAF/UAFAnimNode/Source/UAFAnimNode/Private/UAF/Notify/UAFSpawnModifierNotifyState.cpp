// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Notify/UAFSpawnModifierNotifyState.h"

#include "UAF/Notify/UAFSpawnModifierNotifyHandler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSpawnModifierNotifyState)

UUAFSpawnModifierNotifyState::UUAFSpawnModifierNotifyState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Handler = GetMutableDefault<UUAFSpawnModifierNotifyHandler>();

#if WITH_EDITORONLY_DATA
	NotifyColor = FColor(110, 150, 200, 255);
#endif
}

TInstancedStruct<UE::UAF::FUAFNotifyInjectedModifierDesc> UUAFSpawnModifierNotifyState::MakeModifierNodeDesc(const FUAFNotifyPayload& InPayload) const
{
	checkf(false, TEXT("Did not implement node desc creation"));
	return TInstancedStruct<UE::UAF::FUAFNotifyInjectedModifierDesc>();
}
