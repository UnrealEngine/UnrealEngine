// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"

#include "IWaterInput.generated.h"

class FWaterInputProxy;
class AWaterZone;

UINTERFACE(MinimalAPI)
class UWaterInput : public UInterface
{
	GENERATED_BODY()
};

class IWaterInput
{
	GENERATED_BODY()

public:
	/** Assigned zone for displacement inputs. An unavailable assignment does not select a different zone. */
	virtual AWaterZone* GetWaterZone() const { return nullptr; }

	/** Game-thread readiness; unready inputs remain registered while their resources become available. */
	virtual bool IsReady() const { return true; }

	/** Create one proxy for all supported stages on the game thread. The caller takes ownership; null means inactive. */
	virtual FWaterInputProxy* CreateWaterInputProxy() const { return nullptr; }
};
