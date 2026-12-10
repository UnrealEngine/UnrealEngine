// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::EdGraphStandalone::Private
{
	// The next four bytes, without moving past them: a layout refuses a bool that is neither 0
	// nor 1 before FArchive logs reading it as an error.
	inline uint32 PeekUInt32(FArchive& Ar)
	{
		const int64 Position = Ar.Tell();
		uint32 Value = MAX_uint32;
		Ar.Serialize(&Value, sizeof(Value));
		Ar.Seek(Position);
		return Value;
	}
}
