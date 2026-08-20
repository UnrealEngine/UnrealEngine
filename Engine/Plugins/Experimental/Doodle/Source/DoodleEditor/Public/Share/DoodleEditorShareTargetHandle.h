// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::Doodle
{

/** Handle to a registered share target, if valid. */
struct FShareTargetHandle
{
	bool IsValid() const
	{
		return Id != 0;
	}

	void Reset()
	{
		Id = 0;
	}

private:
	uint32 Id = 0;
	friend class FShareTargetRegistry;
};

} // UE::Doodle
