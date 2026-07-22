// Copyright Epic Games, Inc. All Rights Reserved.

#include "Notify/UAFAnimNotify.h"
#include "Notify/UAFNotifyHandler.h"

#include "Animation/AnimTypes.h"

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

bool UE::UAF::Notify::ShouldPredictNotify(const FAnimNotifyEvent& InEvent)
{
	// For now we only prdict notify states
	const UUAFAnimNotifyState* UAFNotifyState = Cast<UUAFAnimNotifyState>(InEvent.NotifyStateClass);
	return UAFNotifyState != nullptr && UAFNotifyState->Handler != nullptr && UAFNotifyState->Handler->GetShouldPredictNotify();
}

bool UE::UAF::Notify::IsImmediateNotify(const FAnimNotifyEvent& InEvent)
{
	// @TODO: For now only notify states support immediate handling
	const UUAFAnimNotifyState* UAFNotifyState = Cast<UUAFAnimNotifyState>(InEvent.NotifyStateClass);
	return UAFNotifyState != nullptr && UAFNotifyState->Handler != nullptr && UAFNotifyState->Handler->GetIsImmediate();
}

