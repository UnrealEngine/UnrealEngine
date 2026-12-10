// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"
#include "UObject/ObjectMacros.h"

#include "ODSCServerCommandlet.generated.h"

/**
 * Answers on demand shader compilation requests from cooked clients.
 * Clients connect with -odschost=<address of this machine>.
 *
 * Supported arguments:
 *   -targetplatform
 *   -port
 *   -platformprotocol
 *   -forceclose: Exit when the last client disconnects, or when no client has connected within -timeout.
 *   -timeout=<seconds>: Idle limit for -forceclose, default 180.
 *   -odscheartbeat=<seconds>: How often to log the server state, default 30. 0 disables.
 *
 * Run with -RunAsCookCommandlet so that asset registry and material loading use the more efficient cook time behaviors.
 */
UCLASS()
class UODSCServerCommandlet : public UCommandlet
{
	GENERATED_UCLASS_BODY()

public:
	virtual int32 Main(FString const& InParams) override;
};
