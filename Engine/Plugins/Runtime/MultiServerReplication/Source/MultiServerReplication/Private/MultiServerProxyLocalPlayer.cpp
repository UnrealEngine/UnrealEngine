// Copyright Epic Games, Inc. All Rights Reserved.

#include "MultiServerProxyLocalPlayer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MultiServerProxyLocalPlayer)

// Both overloads mirror ULocalPlayer::PlayerAdded minus SubsystemCollection.Initialize, so anything added to the base version must be added here too.

void UMultiServerProxyLocalPlayer::PlayerAdded(UGameViewportClient* InViewportClient, int32 InControllerID)
{
	ViewportClient = InViewportClient;
	SetControllerId(InControllerID);
}

void UMultiServerProxyLocalPlayer::PlayerAdded(UGameViewportClient* InViewportClient, FPlatformUserId InUserId)
{
	ViewportClient = InViewportClient;
	SetPlatformUserId(InUserId);
}
