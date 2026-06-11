// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"

#define UE_API COMPONENT_API

namespace verse
{
	// HACK: RAII guard that sets the server physics frame target for predicts mutations.
	// Construct before broadcasting a predicts event on the server; destructs to clear.
	class FScopedServerFrameTarget
	{
		FScopedServerFrameTarget() = delete;
		FScopedServerFrameTarget(const FScopedServerFrameTarget&) = delete;
		FScopedServerFrameTarget& operator=(const FScopedServerFrameTarget&) = delete;
		FScopedServerFrameTarget(FScopedServerFrameTarget&&) = delete;
		FScopedServerFrameTarget& operator=(FScopedServerFrameTarget&&) = delete;
		
	public:
		UE_API explicit FScopedServerFrameTarget(int32 InFrameTarget);
		UE_API ~FScopedServerFrameTarget();
		UE_API int32 GetFrameTarget() const;
	};
}

#undef UE_API
