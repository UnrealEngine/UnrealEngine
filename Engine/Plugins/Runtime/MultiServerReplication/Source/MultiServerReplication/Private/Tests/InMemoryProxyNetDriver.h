// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MultiServerProxy.h"
#include "InMemoryProxyNetDriver.generated.h"

/**
 * Proxy driver variants on the in-memory loopback subsystem so the whole test topology shares one port namespace.
 * Test use only: IsAvailable() is false outside the editor, so non-editor builds fall back to the real proxy drivers.
 */
UCLASS(transient)
class UInMemoryProxyNetDriver : public UProxyNetDriver
{
	GENERATED_BODY()

public:
	UInMemoryProxyNetDriver(const FObjectInitializer& ObjectInitializer);

	//~ Begin UIpNetDriver Interface
	virtual class ISocketSubsystem* GetSocketSubsystem() override;
	virtual bool IsAvailable() const override;
	//~ End UIpNetDriver Interface
};

/** Backend counterpart to UInMemoryProxyNetDriver for the proxy's outgoing game server connections. */
UCLASS(transient)
class UInMemoryProxyBackendNetDriver : public UProxyBackendNetDriver
{
	GENERATED_BODY()

public:
	UInMemoryProxyBackendNetDriver(const FObjectInitializer& ObjectInitializer);

	//~ Begin UIpNetDriver Interface
	virtual class ISocketSubsystem* GetSocketSubsystem() override;
	virtual bool IsAvailable() const override;
	//~ End UIpNetDriver Interface
};
