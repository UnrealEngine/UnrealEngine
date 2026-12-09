// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IpNetDriver.h"
#include "UObject/ObjectMacros.h"
#include "InMemoryNetDriver.generated.h"

/**
 * IpNetDriver over the in-memory loopback subsystem; gives FTestWorlds deterministic packet delivery. Test use only:
 * IsAvailable() is false outside the editor, so non-editor builds fall back to the definition's fallback driver.
 */
UCLASS(transient, config=Engine)
class UInMemoryNetDriver : public UIpNetDriver
{
	GENERATED_BODY()

public:
	UInMemoryNetDriver(const FObjectInitializer& ObjectInitializer);

	//~ Begin UIpNetDriver Interface
	virtual class ISocketSubsystem* GetSocketSubsystem() override;
	virtual bool IsAvailable() const override;
	//~ End UIpNetDriver Interface
};
