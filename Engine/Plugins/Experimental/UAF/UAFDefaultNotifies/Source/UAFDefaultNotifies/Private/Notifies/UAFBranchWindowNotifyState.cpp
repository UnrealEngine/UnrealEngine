// Copyright Epic Games, Inc. All Rights Reserved.

#include "Notifies/UAFBranchWindowNotifyState.h"

#include "Handlers/UAFBranchWindowNotifyHandler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBranchWindowNotifyState)

UUAFBranchWindowNotifyState::UUAFBranchWindowNotifyState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Handler = GetMutableDefault<UUAFBranchWindowNotifyHandler>();

#if WITH_EDITORONLY_DATA
	NotifyColor = FColor(110, 200, 150, 255);
#endif
}

FString UUAFBranchWindowNotifyState::GetNotifyName_Implementation() const
{
	if (WindowTag.IsValid())
	{
		return WindowTag.ToString();
	}
	return Super::GetNotifyName_Implementation();
}
