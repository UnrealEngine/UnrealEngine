// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
