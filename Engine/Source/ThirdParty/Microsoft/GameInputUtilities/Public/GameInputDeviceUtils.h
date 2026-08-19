// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameInputBaseIncludes.h"

namespace UE::GameInput
{
	/**
	 * Version-agnostic wrapper for IGameInputDevice::GetDeviceInfo, which changed from returning
	 * the info pointer directly ("v0") to an out-param + HRESULT signature in GameInput v1.
	 *
	 * @return The device info, or nullptr if the device is null or the query fails.
	 */
	inline const GameInputDeviceInfo* GetDeviceInfo(IGameInputDevice* Device)
	{
		if (!Device)
		{
			return nullptr;
		}
		const GameInputDeviceInfo* Info = nullptr;
#if GAMEINPUT_API_VERSION >= 1
		Device->GetDeviceInfo(&Info);
#else
		Info = Device->GetDeviceInfo();
#endif
		return Info;
	}
}