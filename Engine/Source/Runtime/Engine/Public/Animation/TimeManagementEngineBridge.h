// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/FrameRate.h"

/**
 * Engine-facing bridge to the TimeManagement module. Lets Engine query the canonical list of common
 * frame rates without depending on (or naming the types of) the TimeManagement module. TimeManagement
 * installs the singleton at module startup via SetTimeManagementEngineBridge(); Engine reads it via
 * GetTimeManagementEngineBridge(). A plain owned pointer - no module-feature registry lookup.
 */
class ITimeManagementEngineBridge
{
public:
	virtual ~ITimeManagementEngineBridge() = default;

	/** Append the canonical common frame rates (e.g. 24 / 25 / 30 / 60 fps) to OutFrameRates. */
	virtual void GetCommonFrameRates(TArray<FFrameRate>& OutFrameRates) const = 0;
};

/** Installs (or, with nullptr, clears) the bridge. Called by the TimeManagement module at startup/shutdown. */
ENGINE_API void SetTimeManagementEngineBridge(ITimeManagementEngineBridge* InBridge);

/** Returns the installed bridge, or nullptr if the TimeManagement module is not loaded. */
ENGINE_API ITimeManagementEngineBridge* GetTimeManagementEngineBridge();
