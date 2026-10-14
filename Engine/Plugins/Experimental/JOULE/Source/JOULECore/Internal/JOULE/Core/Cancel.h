// Copyright Epic Games, Inc. All Rights Reserved.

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
