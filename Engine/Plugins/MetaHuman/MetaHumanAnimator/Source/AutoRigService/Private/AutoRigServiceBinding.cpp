// Copyright Epic Games, Inc.All Rights Reserved.

#include "AutoRigServiceBinding.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AutoRigServiceBinding)

UAutorigServiceBrowserBinding::UAutorigServiceBrowserBinding(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UAutorigServiceBrowserBinding::LoginSessionId(const FString& id)
{
	SessionId = id;
	(void)OnAutoRigServiceBindSessionDelegate.ExecuteIfBound();
}

void UAutorigServiceBrowserBinding::SetBindCallback(
	FOnAutoRigServiceBindSessionDelegate&& OnAutoRigServiceBindSessionDelegate_)
{
	OnAutoRigServiceBindSessionDelegate = MoveTemp(OnAutoRigServiceBindSessionDelegate_);
}

