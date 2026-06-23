// Copyright Epic Games, Inc. All Rights Reserved.

#include "Notify/UAFAnimNotify.h"
#include "Notify/UAFNotifyHandler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimNotify)

UUAFAnimNotify::UUAFAnimNotify(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

FString UUAFAnimNotify::GetNotifyName_Implementation() const
{
	return Handler != nullptr ? Handler->GetName() : Super::GetNotifyName_Implementation();
}

UUAFAnimNotifyState::UUAFAnimNotifyState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

FString UUAFAnimNotifyState::GetNotifyName_Implementation() const
{
	return Handler != nullptr ? Handler->GetName() : Super::GetNotifyName_Implementation();
}

