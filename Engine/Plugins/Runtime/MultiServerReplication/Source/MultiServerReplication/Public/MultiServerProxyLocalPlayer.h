// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/LocalPlayer.h"

#include "MultiServerProxyLocalPlayer.generated.h"

/**
 * The local player class a proxy can use for the players it adds per backend connection.
 *
 * A proxy's local players stand in for clients playing on game servers: they own a control channel and
 * carry a player id, and nothing on a proxy renders or takes input. This class creates no
 * ULocalPlayerSubsystem, so GetSubsystem returns null for every subsystem class. ULocalPlayer::GetWorld()
 * resolves through UGameViewportClient, which a proxy does not have, so a subsystem would have no world
 * to act on. Projects select it with the net.proxy.LocalPlayerClass console variable.
 */
UCLASS()
class MULTISERVERREPLICATION_API UMultiServerProxyLocalPlayer : public ULocalPlayer
{
	GENERATED_BODY()

public:

	//~ Begin ULocalPlayer interface
	virtual void PlayerAdded(UGameViewportClient* InViewportClient, int32 InControllerID) override;
	virtual void PlayerAdded(UGameViewportClient* InViewportClient, FPlatformUserId InUserId) override;
	//~ End ULocalPlayer interface
};
