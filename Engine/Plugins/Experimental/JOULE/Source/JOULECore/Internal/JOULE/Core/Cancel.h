// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"

#include <atomic>

namespace JOULE
{
	inline bool CancelRequested(const FBuildContext& Ctx)
	{
		return Ctx.Cancel != nullptr && Ctx.Cancel->bRequested.load(std::memory_order_relaxed);
	}
}
