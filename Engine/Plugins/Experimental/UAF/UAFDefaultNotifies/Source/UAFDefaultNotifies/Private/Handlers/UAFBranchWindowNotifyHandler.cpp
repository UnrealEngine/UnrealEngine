// Copyright Epic Games, Inc. All Rights Reserved.

#include "Handlers/UAFBranchWindowNotifyHandler.h"

#include "Notifies/UAFBranchWindowNotifyState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBranchWindowNotifyHandler)

UUAFBranchWindowNotifyHandler::UUAFBranchWindowNotifyHandler(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetNotifyClass(UUAFBranchWindowNotifyState::StaticClass());

	// Don't filter by class. We want to support being in multiple branch windows with different tags
	SetFilterMode(EUAFNotifyFilterMode::FireAll);

	// Support prediction.
	SetShouldPredictNotify(true);
}
