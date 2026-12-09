// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "StateTreeUXSettings.generated.h"

/** How each user last left the State Tree UX views; kept per user and per project, never in the asset. */
UCLASS(config = EditorPerProjectUserSettings)
class UUAFSandboxStateTreeUXSettings : public UObject
{
	GENERATED_BODY()

public:
	/** State Graph: chevrons along each wire pointing the way it runs. */
	UPROPERTY(config)
	bool bShowArrows = true;

	/** State Graph: exits on the right, entries on the left, self re-entry on top. */
	UPROPERTY(config)
	bool bFixedSides = false;

	/** State Graph filters: kinds of state hidden from the graph, by name ("State", "Group"). */
	UPROPERTY(config)
	TArray<FName> HiddenKinds;

	static UUAFSandboxStateTreeUXSettings& Get()
	{
		return *GetMutableDefault<UUAFSandboxStateTreeUXSettings>();
	}

	void Save()
	{
		SaveConfig();
	}
};
